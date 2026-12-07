#if PIKI_USE_JAUDIO
#include "port/jaudio_host.h"
#endif
#include "pc_window.h"
#include "pc_menu_pad.h"
#include "pc_dpad_keys.h"
#if PIKI_P2_HOST
#include "pc_menu_pointer.h"
#endif
#include "pc_text_box.h"
#include "pc_mac_keys.h"
#include "pc_pad_filter.h"

static_assert(PAD_BUTTON_LEFT == PC_MENU_PAD_LEFT && PAD_BUTTON_RIGHT == PC_MENU_PAD_RIGHT
                  && PAD_BUTTON_DOWN == PC_MENU_PAD_DOWN && PAD_BUTTON_UP == PC_MENU_PAD_UP
                  && PAD_BUTTON_A == PC_MENU_PAD_A && PAD_BUTTON_B == PC_MENU_PAD_B
                  && PAD_BUTTON_START == PC_MENU_PAD_START,
              "menu pad bits must match the GameCube pad");
#include "pc_gyro.h"
#include "pc_xinput_usb.h"
#include "pc_icon.h"
#include "pc_speedrun.h"
#if PIKI_PC_TOUCH
#include "gl/pc_gfx.h"
#include "touch/pc_touch.h"
#endif
#if defined(__ANDROID__)
#include "android/pc_android.h"
#elif defined(__linux__)
#include "pc_gpu_preference.h"
#include <X11/Xlib.h>
#endif
#include <cstdio>
#include <cstring>
#include <cctype>
#include <algorithm>
#include <chrono>
#include <thread>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

static bool sDebugDayEndRequested = false; // DEBUG: F9 fin del dia
static Uint32 sDebugDayEndRequestMs = 0;   // cuando se pulso (una pulsacion vieja no vale)

static SDL_Window*   sWindow = nullptr;
static SDL_GLContext sGLContext = nullptr;
// Mandos resueltos por jugador: sControllers[0] = P1, [1] = P2. Se recalculan
// desde sOpenPads + sPlayerDevice cada vez que cambia algo (resolvePlayerPads).
static SDL_GameController* sControllers[2] = { nullptr, nullptr };
#define sController sControllers[0]
static bool sSwarmHeldP2 = false;

// Todos los mandos abiertos, y el dispositivo asignado a cada jugador. Sin
// asignación explícita (1 jugador, o antes de pasar por el menú) P1 = teclado
// + primer mando y P2 = segundo mando.
struct PcOpenPad {
	SDL_GameController* ctl;
	SDL_JoystickID id;
};
static std::vector<PcOpenPad> sOpenPads;
struct PcPlayerDevice {
	int kind;          // PC_INPUT_DEV_*
	SDL_JoystickID id; // solo si kind == GAMEPAD
};
static PcPlayerDevice sPlayerDevice[2] = { { PC_INPUT_DEV_NONE, -1 }, { PC_INPUT_DEV_NONE, -1 } };
static bool sPlayerDeviceExplicit = false;
static int  sKeyboardOwner = 0; // jugador que recibe teclado (0 salvo asignación)

// Última pulsación vista en el bucle de eventos, para el menú "pulsa un botón".
static int            sLastPressKind   = PC_INPUT_DEV_NONE;
static SDL_JoystickID sLastPressId     = -1;
static unsigned       sLastPressSerial = 0;
static unsigned       sLastPressTaken  = 0;
static bool sShouldClose = false;
static bool sLastInputIsGamepad = false;

// DualSense on Linux also shows up as a motion-sensor joystick. Gravity on
// that device's Y axis looks like a held stick, so the F1 menu walks itself.
// On Android the same words are the name of the merged gamepad (issue #213).
static bool pc_joystick_is_secondary(int index)
{
	const char* name = SDL_JoystickNameForIndex(index);
	if (!name)
		name = SDL_GameControllerNameForIndex(index);
	const SDL_JoystickGUID guid = SDL_JoystickGetDeviceGUID(index);
#if defined(__ANDROID__)
	const bool android = true;
#else
	const bool android = false;
#endif
	return pc_pad_is_auxiliary_device(name, android, guid.data);
}

// Abre el joystick en la primera ranura libre (P1 y luego P2).
static SDL_GameController* pc_find_open_pad(SDL_JoystickID id)
{
	for (const PcOpenPad& p : sOpenPads)
		if (p.id == id)
			return p.ctl;
	return nullptr;
}

static void resolvePlayerPads()
{
	sControllers[0] = nullptr;
	sControllers[1] = nullptr;
	sKeyboardOwner  = 0;
	if (!sPlayerDeviceExplicit) {
		if (sOpenPads.size() > 0) sControllers[0] = sOpenPads[0].ctl;
		if (sOpenPads.size() > 1) sControllers[1] = sOpenPads[1].ctl;
		return;
	}
	for (int p = 0; p < 2; p++) {
		if (sPlayerDevice[p].kind == PC_INPUT_DEV_GAMEPAD)
			sControllers[p] = pc_find_open_pad(sPlayerDevice[p].id);
		else if (sPlayerDevice[p].kind == PC_INPUT_DEV_KEYBOARD)
			sKeyboardOwner = p;
	}
}

// Android puede enumerar un dispositivo virtual/auxiliar antes que el mando
// físico. En modo automático, el mando que produce una pulsación pasa a P1;
// una asignación explícita de cooperativo conserva siempre sus propietarios.
static void pc_auto_promote_pad(SDL_JoystickID id)
{
	if (sPlayerDeviceExplicit || id < 0 || sOpenPads.empty() || sOpenPads[0].id == id)
		return;
	for (size_t i = 1; i < sOpenPads.size(); ++i) {
		if (sOpenPads[i].id != id)
			continue;
		std::swap(sOpenPads[0], sOpenPads[i]);
		resolvePlayerPads();
		return;
	}
}

bool pc_host_alloc_active();
void pc_host_alloc_set(bool active);
namespace {
// Memoria del port que vive mas que la seccion actual: malloc, no el heap JKR
// (operator new va al heap de la seccion, que se destruye al cambiar).
struct PcHostAllocScope {
	bool prev = pc_host_alloc_active();
	PcHostAllocScope() { pc_host_alloc_set(true); }
	~PcHostAllocScope() { pc_host_alloc_set(prev); }
};
} // namespace
static bool pc_controller_open_slot(int index)
{
	PcHostAllocScope pcHostAlloc;
	if (!SDL_IsGameController(index) || pc_joystick_is_secondary(index)) {
		// Diagnóstico (issue #213): un mando que no se abre no dejaba rastro.
		char guid[33] = {};
		SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(index), guid, sizeof(guid));
		const char* name = SDL_JoystickNameForIndex(index);
		printf("[PC Port] Joystick #%d not opened (%s): %s guid=%s\n", index,
		       SDL_IsGameController(index) ? "auxiliary device" : "no controller mapping", name ? name : "?", guid);
		fflush(stdout);
		return false;
	}
	SDL_GameController* ctl = SDL_GameControllerOpen(index);
	if (!ctl)
		return false;
	const SDL_JoystickID id = SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(ctl));
	if (pc_find_open_pad(id)) {
		SDL_GameControllerClose(ctl); // ya lo teníamos (SDL cuenta referencias)
		return false;
	}
	sOpenPads.push_back({ ctl, id });
	if (sOpenPads.size() == 1)
		sLastInputIsGamepad = true;
	printf("[PC Port] Opened Game Controller #%d (id %d): %s\n", (int)sOpenPads.size(), (int)id, SDL_GameControllerName(ctl));
	fflush(stdout);
	resolvePlayerPads();
	return true;
}

static void pc_controller_close_instance(SDL_JoystickID which)
{
	for (size_t i = 0; i < sOpenPads.size(); i++) {
		if (sOpenPads[i].id != which)
			continue;
		SDL_GameControllerClose(sOpenPads[i].ctl);
		sOpenPads.erase(sOpenPads.begin() + i);
		for (int p = 0; p < 2; p++) {
			if (sPlayerDevice[p].kind == PC_INPUT_DEV_GAMEPAD && sPlayerDevice[p].id == which) {
				sPlayerDevice[p].kind = PC_INPUT_DEV_NONE;
				sPlayerDevice[p].id   = -1;
			}
		}
		if (sOpenPads.empty())
			sLastInputIsGamepad = false;
		printf("[PC Port] Game Controller (id %d) disconnected\n", (int)which);
		break;
	}
	resolvePlayerPads();
}
static int sWindowWidth = 1280;
static int sWindowHeight = 720;
static int sRequestedWidth = 1280;
static int sRequestedHeight = 720;
static int sLogicalRetraceInterval = 1;

// Mouse wheel notches accumulated since the last consumer read them. The wheel
// is a discrete, edge-shaped input: events arrive once per notch and are gone,
// so they have to be banked here until a logical tick collects them, exactly
// like the pad's edge-shaped buttons.
static Uint32 sMousePressedMask = 0; // real presses since the last take
static Uint32 sRealMouseButtons = 0; // real buttons still held
static Uint32 sPadMousePressed = 0;  // real presses since the last pad sample (issue #165)
static int sMouseWheelSteps = 0;
static float sTouchZoomDelta = 0.0f;
// Co-op: giro y cabeceo de la cámara de cada jugador (docs/PLAN_COOP.md §6.7).
// sInputPlayer es el jugador de lo que se está leyendo: el teclado y el ratón
// son de quien tenga el teclado, cada mando de su jugador, la pantalla táctil
// del 1.
static float sCameraDragP[2]  = { 0.0f, 0.0f };
static float sCameraPitchP[2] = { 0.0f, 0.0f };
static int sInputPlayer       = 0;
static double sTargetRefreshRate = 60.0;
static std::chrono::steady_clock::time_point sNextPresentDeadline;

// Settings-menu video state (PC only).
static bool sVsyncEnabled = true;   // presentation pacing on/off
static bool sMonitorVsyncMode = false;
static bool sMonitorVsyncFallback = false;
static int sDriverSwapInterval = 0;
static char sLastVideoError[256] = { 0 };

// Keyboard remapping state (PC only).
static SDL_Scancode sKeyBindings[PC_KEY_ACT_COUNT];
// Issue #68: segunda tecla por acción. Los clics que antes estaban fijos en
// el código (izquierdo = A, derecho = B, central = Z) son sus valores por defecto.
static SDL_Scancode sKeyBindings2[PC_KEY_ACT_COUNT];
static bool sSwarmHeld = false; // PC_KEY_ACT_SWARM sampled by the last poll

// Lock-On y Charge se consumen como flanco: el bucle sondea el mando muchas
// veces entre ticks lógicos, así que la pulsación se guarda hasta que alguien
// la lee, y el estado anterior evita que se repita mientras se mantiene.
// Por jugador (co-op): cada uno con su teclado o su mando.
static bool sLockOnWasDown[2]      = { false, false };
static bool sFirstPersonWasDown[2] = { false, false };
static bool sGyroRecenterWasDown = false;
static bool sSwarmWasDown[2]  = { false, false };
static bool sLockOnPending[2] = { false, false };
static bool sSwarmPending[2]  = { false, false };

bool pc_window_swarm_held(void) { return sSwarmHeld; }
static bool sKeyBindingsInitialized = false;
// Physical Enter, including a Mac portable Return key and a key the state
// array missed. Sampled with the keyboard state in the menu translator.
static PcMenuEnterLatch sEnterLatch = {};

// Gamepad remapping state.
static int sGamepadBindings[PC_KEY_ACT_COUNT];
static bool sGamepadBindingsInitialized = false;
static int sStickDeadZone = 8;
static int sStickInvert = 0;
static int sCStickInvert = 0;

// Mouse input state for cursor (C-stick) control
static bool sMouseRelativeMode = false;
static int sMouseCenterX = 0;
// Centre of the window as it is now (fullscreen included), not the stored
// windowed size.
static void warpMouseToCentre() {
    int w = 0, h = 0;
    SDL_GetWindowSize(sWindow, &w, &h);
    SDL_WarpMouseInWindow(sWindow, w / 2, h / 2);
}
static int sMouseCenterY = 0;

// Control mode
static int sControlMode = PC_CONTROL_CLASSIC;
// Con un mando conectado el cursor va con su stick: Mouse Cursor no aplica.
static int effectiveControlMode() {
    return (pc_speedrun_active() || !sOpenPads.empty()) ? PC_CONTROL_CLASSIC : sControlMode;
}
static float sMouseSensitivity = 2.0f;
static bool sSettingsMenuOpen = false;

// Virtual cursor (mouse-controlled cursor, separate from movement stick)
static s8 sVirtualCursorX = 0;
static s8 sVirtualCursorY = 0;

// Mouse cursor delta for direct mouse input (PC_CONTROL_MOUSE_CURSOR relative mode)
static float sMouseCursorDeltaX = 0.0f;
static float sMouseCursorDeltaY = 0.0f;

// Default keyboard bindings (comfortable layout: mouse handles cursor/C-stick).
const SDL_Scancode kDefaultKeyBindings[PC_KEY_ACT_COUNT] = {
    /* PC_KEY_ACT_A       */ SDL_SCANCODE_SPACE,      // A: Space / Left Click
    /* PC_KEY_ACT_B       */ SDL_SCANCODE_LCTRL,      // B: Ctrl / Right Click
    /* PC_KEY_ACT_X       */ SDL_SCANCODE_X,          // X: X key
    /* PC_KEY_ACT_Y       */ SDL_SCANCODE_Y,          // Y: Y key
    /* PC_KEY_ACT_Z       */ SDL_SCANCODE_Z,          // Z: Z key / Mouse wheel click
    /* PC_KEY_ACT_START   */ SDL_SCANCODE_RETURN,     // Start: Enter
    /* PC_KEY_ACT_L       */ SDL_SCANCODE_Q,          // L: Q
    /* PC_KEY_ACT_R       */ SDL_SCANCODE_E,          // R: E
    /* PC_KEY_ACT_DPAD_UP    */ SDL_SCANCODE_UP,       // D-Pad: Arrow keys
    /* PC_KEY_ACT_DPAD_DOWN  */ SDL_SCANCODE_DOWN,
    /* PC_KEY_ACT_DPAD_LEFT  */ SDL_SCANCODE_LEFT,
    /* PC_KEY_ACT_DPAD_RIGHT */ SDL_SCANCODE_RIGHT,
    /* PC_KEY_ACT_STICK_UP   */ SDL_SCANCODE_W,        // Main Stick: WASD
    /* PC_KEY_ACT_STICK_DOWN */ SDL_SCANCODE_S,
    /* PC_KEY_ACT_STICK_LEFT */ SDL_SCANCODE_A,
    /* PC_KEY_ACT_STICK_RIGHT*/ SDL_SCANCODE_D,
    /* PC_KEY_ACT_CSTICK_UP   */ SDL_SCANCODE_T,       // C-Stick (fallback): TFGH
    /* PC_KEY_ACT_CSTICK_DOWN */ SDL_SCANCODE_G,
    /* PC_KEY_ACT_CSTICK_LEFT */ SDL_SCANCODE_F,
    /* PC_KEY_ACT_CSTICK_RIGHT*/ SDL_SCANCODE_H,
    /* PC_KEY_ACT_SWARM       */ SDL_SCANCODE_C,
    /* PC_KEY_ACT_LOCKON      */ SDL_SCANCODE_R, // F chocaba con C-Stick Left
    /* PC_KEY_ACT_FIRSTPERSON */ SDL_SCANCODE_V,
    /* PC_KEY_ACT_GYRO_RECENTER */ SDL_SCANCODE_UNKNOWN, // el giroscopio va en el mando
    /* PC_KEY_ACT_SPEEDRUN_RESET */ SDL_SCANCODE_F5,
    /* PC_KEY_ACT_SWARM_STICK */ SDL_SCANCODE_UNKNOWN, // el teclado ya tiene Swarm y TFGH
    /* PC_KEY_ACT_LIEDOWN     */ SDL_SCANCODE_UNKNOWN,
    /* PC_KEY_ACT_AIM_STICK  */ SDL_SCANCODE_UNKNOWN, // el ratón ya apunta
};

SDL_Scancode pc_window_default_key_binding2(int action) {
    switch (action) {
    case PC_KEY_ACT_A: return static_cast<SDL_Scancode>(PC_BIND_MOUSE_BASE + SDL_BUTTON_LEFT);
    case PC_KEY_ACT_B: return static_cast<SDL_Scancode>(PC_BIND_MOUSE_BASE + SDL_BUTTON_RIGHT);
    case PC_KEY_ACT_Z: return static_cast<SDL_Scancode>(PC_BIND_MOUSE_BASE + SDL_BUTTON_MIDDLE);
    // Left Option also opens the pause menu. Enter stays the first binding,
    // and inside the menu it confirms, including Go to Sunset.
    case PC_KEY_ACT_START: return SDL_SCANCODE_LALT;
    // In play the D-pad sprays and switches the Pikmin type; number keys do it too.
    case PC_KEY_ACT_DPAD_UP: return static_cast<SDL_Scancode>(pc_dpad_default_second(0));
    case PC_KEY_ACT_DPAD_DOWN: return static_cast<SDL_Scancode>(pc_dpad_default_second(1));
    case PC_KEY_ACT_DPAD_LEFT: return static_cast<SDL_Scancode>(pc_dpad_default_second(2));
    case PC_KEY_ACT_DPAD_RIGHT: return static_cast<SDL_Scancode>(pc_dpad_default_second(3));
    default: return SDL_SCANCODE_UNKNOWN;
    }
}

// Default gamepad bindings (SDL_GameControllerButton).
const int kDefaultGamepadBindings[PC_KEY_ACT_COUNT] = {
    /* PC_KEY_ACT_A       */ SDL_CONTROLLER_BUTTON_A,
    /* PC_KEY_ACT_B       */ SDL_CONTROLLER_BUTTON_B,
    /* PC_KEY_ACT_X       */ SDL_CONTROLLER_BUTTON_X,
    /* PC_KEY_ACT_Y       */ SDL_CONTROLLER_BUTTON_Y,
    /* PC_KEY_ACT_Z       */ SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,
    /* PC_KEY_ACT_START   */ SDL_CONTROLLER_BUTTON_START,
    /* PC_KEY_ACT_L       */ SDL_CONTROLLER_BUTTON_LEFTSHOULDER,
    /* PC_KEY_ACT_R       */ -1, // Right analog trigger supplies R by default
    /* PC_KEY_ACT_DPAD_UP    */ SDL_CONTROLLER_BUTTON_DPAD_UP,
    /* PC_KEY_ACT_DPAD_DOWN  */ SDL_CONTROLLER_BUTTON_DPAD_DOWN,
    /* PC_KEY_ACT_DPAD_LEFT  */ SDL_CONTROLLER_BUTTON_DPAD_LEFT,
    /* PC_KEY_ACT_DPAD_RIGHT */ SDL_CONTROLLER_BUTTON_DPAD_RIGHT,
    /* PC_KEY_ACT_STICK_UP   */ -1, // Analog stick, no default button
    /* PC_KEY_ACT_STICK_DOWN */ -1,
    /* PC_KEY_ACT_STICK_LEFT */ -1,
    /* PC_KEY_ACT_STICK_RIGHT*/ -1,
    /* PC_KEY_ACT_CSTICK_UP   */ -1, // C-stick, no default button
    /* PC_KEY_ACT_CSTICK_DOWN */ -1,
    /* PC_KEY_ACT_CSTICK_LEFT */ -1,
    /* PC_KEY_ACT_CSTICK_RIGHT*/ -1,
    /* PC_KEY_ACT_SWARM       */ -1, // Optional; D-pad Down is taken by the pad's own D-pad
    /* PC_KEY_ACT_LOCKON      */ SDL_CONTROLLER_BUTTON_RIGHTSTICK,
    /* PC_KEY_ACT_FIRSTPERSON */ SDL_CONTROLLER_BUTTON_LEFTSTICK,
    /* PC_KEY_ACT_GYRO_RECENTER */ -1, // sin botón libre por defecto; se asigna en Controls
    /* PC_KEY_ACT_SPEEDRUN_RESET */ -1, // sin botón libre por defecto; se asigna en Controls
    /* PC_KEY_ACT_SWARM_STICK */ -1, // con Free Camera se asigna en Controls
    /* PC_KEY_ACT_LIEDOWN     */ -1, // mantener X, como en GameCube
    /* PC_KEY_ACT_AIM_STICK  */ -1, // se asigna en Controls
};

// Esquema Switch (Pikmin 2 de Switch): B silba, X retira, Y cambia de capitán,
// ZL mira al frente (y fija con Lock-On), ZR zoom, L + stick derecho swarm,
// stick derecho cámara, R cambia el tipo, clic del stick derecho se tumba.
#define PC_GP_AXIS(axis) (PC_GP_AXIS_BIND + (axis) * 2 + 1)
static const int kSwitchGamepadBindings[PC_KEY_ACT_COUNT] = {
    /* PC_KEY_ACT_A       */ SDL_CONTROLLER_BUTTON_A,
    /* PC_KEY_ACT_B       */ SDL_CONTROLLER_BUTTON_B,
    /* PC_KEY_ACT_X       */ SDL_CONTROLLER_BUTTON_X,
    /* PC_KEY_ACT_Y       */ SDL_CONTROLLER_BUTTON_Y,
    /* PC_KEY_ACT_Z       */ -1, // altura de cámara: stick derecho arriba/abajo
    /* PC_KEY_ACT_START   */ SDL_CONTROLLER_BUTTON_START,
    /* PC_KEY_ACT_L       */ PC_GP_AXIS(SDL_CONTROLLER_AXIS_TRIGGERLEFT),
    /* PC_KEY_ACT_R       */ PC_GP_AXIS(SDL_CONTROLLER_AXIS_TRIGGERRIGHT),
    /* PC_KEY_ACT_DPAD_UP    */ SDL_CONTROLLER_BUTTON_DPAD_UP,
    /* PC_KEY_ACT_DPAD_DOWN  */ SDL_CONTROLLER_BUTTON_DPAD_DOWN,
    /* PC_KEY_ACT_DPAD_LEFT  */ SDL_CONTROLLER_BUTTON_DPAD_LEFT,
    /* PC_KEY_ACT_DPAD_RIGHT */ SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, // R: cambiar tipo
    /* PC_KEY_ACT_STICK_UP   */ -1,
    /* PC_KEY_ACT_STICK_DOWN */ -1,
    /* PC_KEY_ACT_STICK_LEFT */ -1,
    /* PC_KEY_ACT_STICK_RIGHT*/ -1,
    /* PC_KEY_ACT_CSTICK_UP   */ -1,
    /* PC_KEY_ACT_CSTICK_DOWN */ -1,
    /* PC_KEY_ACT_CSTICK_LEFT */ -1,
    /* PC_KEY_ACT_CSTICK_RIGHT*/ -1,
    /* PC_KEY_ACT_SWARM       */ -1,
    /* PC_KEY_ACT_LOCKON      */ -1, // ZL, si el mod Lock-On está activo
    /* PC_KEY_ACT_FIRSTPERSON */ SDL_CONTROLLER_BUTTON_LEFTSTICK,
    /* PC_KEY_ACT_GYRO_RECENTER */ -1,
    /* PC_KEY_ACT_SPEEDRUN_RESET */ -1,
    /* PC_KEY_ACT_SWARM_STICK */ SDL_CONTROLLER_BUTTON_LEFTSHOULDER,
    /* PC_KEY_ACT_LIEDOWN     */ SDL_CONTROLLER_BUTTON_RIGHTSTICK,
    /* PC_KEY_ACT_AIM_STICK  */ -1, // se asigna en Controls
};
static int sPadScheme = PC_PAD_SCHEME_GAMECUBE;
static int sRsAimMode = PC_RS_AIM_OFF;
static float sRsAimSens = 1.0f;
void pc_window_set_rs_aim(int mode, float sens) {
    sRsAimMode = (mode >= PC_RS_AIM_OFF && mode <= PC_RS_AIM_ALWAYS) ? mode : PC_RS_AIM_OFF;
    sRsAimSens = std::clamp(sens, 0.25f, 3.0f);
}

void pc_window_set_pad_scheme(int scheme) {
    sPadScheme = (scheme >= 0 && scheme < PC_PAD_SCHEME_COUNT) ? scheme : PC_PAD_SCHEME_GAMECUBE;
}
int pc_window_get_pad_scheme(void) { return sPadScheme; }
int pc_window_scheme_default_gamepad_binding(int scheme, int action) {
    if (action < 0 || action >= PC_KEY_ACT_COUNT) return -1;
    return scheme == PC_PAD_SCHEME_SWITCH ? kSwitchGamepadBindings[action] : kDefaultGamepadBindings[action];
}

// Action names for UI display.
static const char* kKeyActionNames[PC_KEY_ACT_COUNT] = {
    "A", "B", "X", "Y", "Z", "Start", "L", "R",
    "D-Pad Up", "D-Pad Down", "D-Pad Left", "D-Pad Right",
    "Stick Up", "Stick Down", "Stick Left", "Stick Right",
    "C-Stick Up", "C-Stick Down", "C-Stick Left", "C-Stick Right",
    "Swarm to cursor",
    "Lock-On", "First Person", "Gyro Recenter", "Speedrun Reset",
    "Swarm with right stick (hold)", "Lie down",
    "Aim cursor with right stick (hold)",
};

static void initKeyBindings() {
    if (sKeyBindingsInitialized) return;
    for (int i = 0; i < PC_KEY_ACT_COUNT; i++) {
        sKeyBindings[i] = kDefaultKeyBindings[i];
        sKeyBindings2[i] = pc_window_default_key_binding2(i);
    }
    sKeyBindingsInitialized = true;
}

void pc_window_set_key_binding2(int action, SDL_Scancode scancode) {
    if (action < 0 || action >= PC_KEY_ACT_COUNT) return;
    initKeyBindings();
    sKeyBindings2[action] = scancode;
}

SDL_Scancode pc_window_get_key_binding2(int action) {
    if (action < 0 || action >= PC_KEY_ACT_COUNT) return SDL_SCANCODE_UNKNOWN;
    initKeyBindings();
    return sKeyBindings2[action];
}

void pc_window_set_key_binding(int action, SDL_Scancode scancode) {
    if (action < 0 || action >= PC_KEY_ACT_COUNT) return;
    initKeyBindings();
    sKeyBindings[action] = scancode;
}

SDL_Scancode pc_window_get_key_binding(int action) {
    if (action < 0 || action >= PC_KEY_ACT_COUNT) return SDL_SCANCODE_UNKNOWN;
    initKeyBindings();
    return sKeyBindings[action];
}

const char* pc_window_get_key_action_name(int action) {
    if (action < 0 || action >= PC_KEY_ACT_COUNT) return "";
    return kKeyActionNames[action];
}

static void initGamepadBindings() {
    if (sGamepadBindingsInitialized) return;
    for (int i = 0; i < PC_KEY_ACT_COUNT; i++) {
        sGamepadBindings[i] = -1; // -1 = use default
    }
    sGamepadBindingsInitialized = true;
}

void pc_window_set_gamepad_binding(int action, int button) {
    if (action < 0 || action >= PC_KEY_ACT_COUNT) return;
    initGamepadBindings();
    sGamepadBindings[action] = button;
}

void pc_window_set_stick_dead_zone(int deadZone) {
    sStickDeadZone = std::clamp(deadZone, 0, 127);
}

int pc_window_get_stick_dead_zone(void) {
    return sStickDeadZone;
}

void pc_window_set_stick_invert(int flags) {
    sStickInvert = flags & 3;
}

int pc_window_get_stick_invert(void) {
    return sStickInvert;
}

void pc_window_set_cstick_invert(int flags) {
    sCStickInvert = flags & 3;
}

int pc_window_get_cstick_invert(void) {
    return sCStickInvert;
}

int pc_window_get_gamepad_binding(int action) {
    if (action < 0 || action >= PC_KEY_ACT_COUNT) return -1;
    initGamepadBindings();
    if (sGamepadBindings[action] == PC_GP_BIND_NONE) return -1;
    if (sGamepadBindings[action] >= 0) return sGamepadBindings[action];
    return pc_window_scheme_default_gamepad_binding(sPadScheme, action);
}

bool pc_window_last_input_is_gamepad(void)
{
	return sLastInputIsGamepad;
}

static int sPromptPlayer = -1;
void pc_window_set_prompt_player(int player) { sPromptPlayer = player; }

// Teclado o mando para las etiquetas de un texto: el dispositivo asignado al
// jugador al que va el texto, o el último usado si no hay asignación.
static bool promptUsesGamepad()
{
	if (sPromptPlayer >= 0 && sPromptPlayer < 2 && sPlayerDeviceExplicit) {
		if (sPlayerDevice[sPromptPlayer].kind == PC_INPUT_DEV_GAMEPAD) return true;
		if (sPlayerDevice[sPromptPlayer].kind == PC_INPUT_DEV_KEYBOARD) return false;
	}
	return sLastInputIsGamepad;
}

static int messageTagToAction(char tag)
{
	switch (tag) {
	case 'a': return PC_KEY_ACT_A;
	case 'b': return PC_KEY_ACT_B;
	case 'c': return PC_KEY_ACT_CSTICK_UP;
	case 'x': return PC_KEY_ACT_X;
	case 'y': return PC_KEY_ACT_Y;
	case 'z': return PC_KEY_ACT_Z;
	case 'l': return PC_KEY_ACT_L;
	case 'r': return PC_KEY_ACT_R;
	default: return -1;
	}
}

static const char* mouseButtonAliasForTag(char tag)
{
	switch (tag) {
	case 'a':
		return "Left Click";
	case 'b':
		return "Right Click";
	case 'z':
		return "Middle Click";
	default:
		return nullptr;
	}
}

int pc_window_prompt_uses_gamepad(void) { return promptUsesGamepad() ? 1 : 0; }

// Nombre corto de lo que hay que pulsar para el botón de GameCube `tag`, en
// el dispositivo en uso: la tecla (o botón del ratón) asignada en F1, o el
// botón del mando asignado. Para los iconos de botón de los mensajes.
void pc_window_key_prompt_label(char tag, char* buf, unsigned bufSize)
{
	if (!buf || bufSize == 0)
		return;
	buf[0] = '\0';
	if (promptUsesGamepad()) {
		int action = -1;
		switch (tag) {
		case 's': snprintf(buf, bufSize, "L Stick"); return;
		case 'c': snprintf(buf, bufSize, "R Stick"); return;
		case 't': snprintf(buf, bufSize, "D-Pad"); return;
		case 'p': action = PC_KEY_ACT_START; break;
		default: action = messageTagToAction(tag); break;
		}
		if (action < 0)
			return;
		const int button = pc_window_get_gamepad_binding(action);
		snprintf(buf, bufSize, "%s", button < 0 ? pc_window_get_key_action_name(action) : pc_window_get_gamepad_button_name(button));
		static const struct {
			const char* from;
			const char* to;
		} kPadShort[] = {
			{ "L Shoulder", "LB" }, { "R Shoulder", "RB" }, { "L Trigger", "LT" }, { "R Trigger", "RT" },
			{ "L Stick", "L3" },    { "R Stick", "R3" },    { "Back", "Select" },
		};
		for (const auto& e : kPadShort) {
			if (strcmp(buf, e.from) == 0) {
				snprintf(buf, bufSize, "%s", e.to);
				break;
			}
		}
		return;
	}
	auto compact4 = [&](int up, int left, int down, int right, const char* fallback) {
		const int acts[4] = { up, left, down, right };
		char out[8]       = { 0 };
		for (int i = 0; i < 4; i++) {
			const SDL_Scancode k = pc_window_get_key_binding(acts[i]);
			const char* name     = pc_bind_is_mouse(k) ? nullptr : SDL_GetScancodeName(k);
			if (!name || !name[0] || name[1] != '\0') {
				snprintf(buf, bufSize, "%s", fallback);
				return;
			}
			out[i] = name[0];
		}
		snprintf(buf, bufSize, "%s", out);
	};
	switch (tag) {
	case 's':
		compact4(PC_KEY_ACT_STICK_UP, PC_KEY_ACT_STICK_LEFT, PC_KEY_ACT_STICK_DOWN, PC_KEY_ACT_STICK_RIGHT, "Move");
		return;
	case 'c':
		compact4(PC_KEY_ACT_CSTICK_UP, PC_KEY_ACT_CSTICK_LEFT, PC_KEY_ACT_CSTICK_DOWN, PC_KEY_ACT_CSTICK_RIGHT, "C-Stick");
		return;
	case 't':
		compact4(PC_KEY_ACT_DPAD_UP, PC_KEY_ACT_DPAD_LEFT, PC_KEY_ACT_DPAD_DOWN, PC_KEY_ACT_DPAD_RIGHT, "D-Pad");
		return;
	case 'p':
		snprintf(buf, bufSize, "%s", pc_window_binding_name(pc_window_get_key_binding(PC_KEY_ACT_START)));
		return;
	default: break;
	}
	const int action = messageTagToAction(tag);
	if (action < 0)
		return;
	snprintf(buf, bufSize, "%s", pc_window_binding_name(pc_window_get_key_binding(action)));
	static const struct {
		const char* from;
		const char* to;
	} kShort[] = {
		{ "Left Shift", "LShift" }, { "Right Shift", "RShift" }, { "Left Ctrl", "LCtrl" }, { "Right Ctrl", "RCtrl" },
		{ "Left Alt", "LAlt" },     { "Right Alt", "RAlt" },     { "Return", "Enter" },    { "Escape", "Esc" },
		{ "Backspace", "Bksp" },    { "CapsLock", "Caps" },      { "Left GUI", "LWin" },   { "Right GUI", "RWin" },
	};
	for (const auto& e : kShort) {
		if (strcmp(buf, e.from) == 0) {
			snprintf(buf, bufSize, "%s", e.to);
			break;
		}
	}
}

void pc_window_message_control_label(char tag, char* buf, unsigned bufSize)
{
	if (!buf || bufSize == 0)
		return;
	buf[0] = '\0';
	const int action = messageTagToAction(tag);
	if (action < 0) {
		snprintf(buf, bufSize, "?");
		return;
	}

	if (promptUsesGamepad()) {
		if (tag == 'c') {
			snprintf(buf, bufSize, "C-Stick");
			return;
		}
		const int button = pc_window_get_gamepad_binding(action);
		if (button < 0) {
			if (action == PC_KEY_ACT_R)
				snprintf(buf, bufSize, "R Trigger");
			else
				snprintf(buf, bufSize, "%s", pc_window_get_key_action_name(action));
			return;
		}
		snprintf(buf, bufSize, "%s", pc_window_get_gamepad_button_name(button));
		return;
	}

	if (tag == 'c') {
		const SDL_Scancode keys[4] = {
		    pc_window_get_key_binding(PC_KEY_ACT_CSTICK_UP),
		    pc_window_get_key_binding(PC_KEY_ACT_CSTICK_LEFT),
		    pc_window_get_key_binding(PC_KEY_ACT_CSTICK_DOWN),
		    pc_window_get_key_binding(PC_KEY_ACT_CSTICK_RIGHT),
		};
		char compact[4] = { 0 };
		bool allSingle = true;
		for (int i = 0; i < 4; i++) {
			const char* name = pc_bind_is_mouse(keys[i]) ? nullptr : SDL_GetScancodeName(keys[i]);
			if (!name || name[1] != '\0') {
				allSingle = false;
				break;
			}
			compact[i] = name[0];
		}
		if (allSingle && compact[0])
			snprintf(buf, bufSize, "%c/%c/%c/%c", compact[0], compact[1], compact[2], compact[3]);
		else
			snprintf(buf, bufSize, "C-Stick");
		return;
	}

	snprintf(buf, bufSize, "%s", pc_window_binding_name(pc_window_get_key_binding(action)));

	// Mouse buttons are fixed conveniences (not F1 remaps): L=A, R=B, M=Z.
	if (effectiveControlMode() != PC_CONTROL_CLASSIC) {
		const char* mouse = mouseButtonAliasForTag(tag);
		if (mouse) {
			const size_t used = strlen(buf);
			if (used + 3 < bufSize)
				snprintf(buf + used, bufSize - used, " / %s", mouse);
		}
	}
}

const char* pc_window_get_gamepad_button_name(int button) {
    if (button < 0) return "None";
    if (button >= PC_GP_AXIS_BIND) {
        const int axis = (button - PC_GP_AXIS_BIND) / 2;
        const int positive = (button - PC_GP_AXIS_BIND) & 1;
        static const char* axisNames[6][2] = {
            { "L Stick Left", "L Stick Right" },
            { "L Stick Up", "L Stick Down" },
            { "R Stick Left", "R Stick Right" },
            { "R Stick Up", "R Stick Down" },
            { "L Trigger", "L Trigger" },
            { "R Trigger", "R Trigger" },
        };
        if (axis >= 0 && axis < 6)
            return axisNames[axis][positive];
        return "Unknown";
    }
    if (button >= SDL_CONTROLLER_BUTTON_MAX) return "Unknown";
    static const char* names[] = {
        "A", "B", "X", "Y", "Back", "Guide", "Start",
        "L Stick", "R Stick", "L Shoulder", "R Shoulder",
        "D-Pad Up", "D-Pad Down", "D-Pad Left", "D-Pad Right",
        "Misc1", "Paddle1", "Paddle2", "Paddle3", "Paddle4",
        "Touchpad"
    };
    if (button < (int)(sizeof(names) / sizeof(names[0]))) return names[button];
    return "Unknown";
}

bool pc_window_gamepad_bind_held(SDL_GameController* controller, int bind)
{
    if (!controller || bind < 0)
        return false;
    if (bind < SDL_CONTROLLER_BUTTON_MAX)
        return SDL_GameControllerGetButton(controller, static_cast<SDL_GameControllerButton>(bind)) != 0;
    if (bind >= PC_GP_AXIS_BIND) {
        const int axis = (bind - PC_GP_AXIS_BIND) / 2;
        const int positive = (bind - PC_GP_AXIS_BIND) & 1;
        if (axis < 0 || axis >= SDL_CONTROLLER_AXIS_MAX)
            return false;
        const int v = SDL_GameControllerGetAxis(controller, static_cast<SDL_GameControllerAxis>(axis));
        return positive ? v > 12000 : v < -12000;
    }
    return false;
}

int pc_window_gamepad_first_held_binding(SDL_GameController* controller)
{
    if (!controller)
        return -1;
    for (int btn = 0; btn < SDL_CONTROLLER_BUTTON_MAX; btn++) {
        if (btn == SDL_CONTROLLER_BUTTON_GUIDE)
            continue;
        if (SDL_GameControllerGetButton(controller, static_cast<SDL_GameControllerButton>(btn)))
            return btn;
    }
    int bestAxis = -1;
    int bestPos = 0;
    int bestAbs = 16000;
    for (int axis = 0; axis < SDL_CONTROLLER_AXIS_MAX; axis++) {
        const int v = SDL_GameControllerGetAxis(controller, static_cast<SDL_GameControllerAxis>(axis));
        const int a = abs(v);
        if (a > bestAbs) {
            bestAbs = a;
            bestAxis = axis;
            bestPos = v > 0 ? 1 : 0;
        }
    }
    if (bestAxis >= 0)
        return PC_GP_AXIS_BIND + bestAxis * 2 + bestPos;
    return -1;
}

bool pc_window_gamepad_any_held(SDL_GameController* controller)
{
    return pc_window_gamepad_first_held_binding(controller) >= 0;
}

void pc_window_reset_key_bindings(void) {
    for (int i = 0; i < PC_KEY_ACT_COUNT; i++) {
        sKeyBindings[i] = kDefaultKeyBindings[i];
        sKeyBindings2[i] = pc_window_default_key_binding2(i);
    }
}

Uint32 pc_window_take_mouse_pressed(void) {
    const Uint32 m = sMousePressedMask;
    sMousePressedMask = 0;
    return m;
}

const char* pc_window_binding_name(int binding) {
    if (binding == SDL_SCANCODE_UNKNOWN) return "None";
    if (pc_bind_is_mouse(binding)) {
        static char name[24];
        switch (binding - PC_BIND_MOUSE_BASE) {
            case SDL_BUTTON_LEFT:   return "Mouse Left";
            case SDL_BUTTON_MIDDLE: return "Mouse Middle";
            case SDL_BUTTON_RIGHT:  return "Mouse Right";
            case SDL_BUTTON_X1:     return "Mouse 4";
            case SDL_BUTTON_X2:     return "Mouse 5";
            default:
                snprintf(name, sizeof(name), "Mouse %d", binding - PC_BIND_MOUSE_BASE);
                return name;
        }
    }
    const char* name = SDL_GetScancodeName(static_cast<SDL_Scancode>(binding));
    return (name && name[0]) ? name : "?";
}

bool pc_window_binding_held(int binding, const Uint8* keys, Uint32 mouseButtons) {
    if (pc_bind_is_mouse(binding)) return (mouseButtons & SDL_BUTTON(binding - PC_BIND_MOUSE_BASE)) != 0;
    return binding >= 0 && binding < SDL_NUM_SCANCODES && keys && keys[binding] != 0;
}

bool pc_window_load_key_bindings(const char* path) {
    initKeyBindings();
    std::ifstream file(path);
    if (!file) return false;
    int action;
    int scancode;
    while (file >> action >> scancode) {
        if (action >= 0 && action < PC_KEY_ACT_COUNT && pc_bind_is_valid(scancode)) {
            sKeyBindings[action] = static_cast<SDL_Scancode>(scancode);
        }
    }
    return true;
}

bool pc_window_save_key_bindings(const char* path) {
    initKeyBindings();
    std::ofstream file(path);
    if (!file) return false;
    for (int i = 0; i < PC_KEY_ACT_COUNT; i++) {
        file << i << ' ' << static_cast<int>(sKeyBindings[i]) << '\n';
    }
    return true;
}

static bool sTextInputWanted = false;

void pc_window_set_text_input_wanted(bool wanted) {
    sTextInputWanted = wanted;
    if (!SDL_WasInit(SDL_INIT_VIDEO)) return;
    if (wanted) SDL_StartTextInput();
    else SDL_StopTextInput();
}

static void pc_window_keep_text_input_off() {
    if (sTextInputWanted) return;
    if (SDL_WasInit(SDL_INIT_VIDEO) && SDL_IsTextInputActive() == SDL_TRUE)
        SDL_StopTextInput();
}

bool pc_window_init(const char* title, int width, int height) {
    // Before the window exists: a system SDL build does not set this, so a
    // held key would open the macOS accent popup (Pikmin 1, issue #206).
    pc_mac_disable_press_and_hold();
    // The PC entry point creates the window before System::Initialise so GX can
    // build its GL resources. PADInit is called later by ControllerMgr and also
    // requests window initialisation. Recreating it there switches to a fresh
    // GL context, leaving all shaders/textures in the first context and causing
    // two black windows. Keep the original window and context instead.
    if (sWindow && sGLContext) {
        SDL_GL_MakeCurrent(sWindow, sGLContext);
        pc_window_keep_text_input_off();
        return true;
    }

    sWindowWidth = width;
    sWindowHeight = height;
    sRequestedWidth = width;
    sRequestedHeight = height;
    sShouldClose = false;

#if defined(__linux__) && !defined(__ANDROID__)
    // NVIDIA GLX on Xwayland raises BadValue from X_GLXCreateContext and the
    // default handler aborts before SDL can return an error. Swallow it so we
    // can drop the vendor and try again.
    XSetErrorHandler([](Display*, XErrorEvent*) -> int { return 0; });
#endif
#if defined(_WIN32) && defined(SDL_HINT_WINDOWS_DPI_AWARENESS)
    // Sin declarar DPI, Windows con escalado (125 %, 150 %...) da al juego
    // una ventana sin bordes más pequeña y la estira: bordes y sombras
    // pixelados hasta que un cambio de monitor recalculaba el DPI.
    SDL_SetHint(SDL_HINT_WINDOWS_DPI_AWARENESS, "permonitorv2");
#endif
#ifdef __ANDROID__
    // Android: los mandos por la entrada del sistema, no por HIDAPI. HIDAPI
    // reclama el DualShock 4 (USB) y, sin permiso USB, no lo abre; el
    // joystick de Android lo da por suyo y no lo crea: el mando no se abría
    // y solo llegaban A/B/Start/Back como teclas (issue #177).
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
#endif

    // Controller input keeps arriving while another window has focus, so
    // streamers and recorders can leave OBS or a browser in front (issue #395).
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER | SDL_INIT_EVENTS) < 0) {
        printf("[PC Port Error] SDL_Init failed: %s\n", SDL_GetError());
        fflush(stdout);
        return false;
    }
    pc_gyro_init();

    // The current GX translation backend intentionally uses compatibility
    // features (GLSL 1.20 attribute/varying syntax and GL_QUADS). A Core
    // profile accepts the context but rejects every draw, producing a black
    // window without an SDL error.
    //
    // GLES mode (PIKI_USE_GLES) requests an ES 3.0 context instead, which has
    // no compatibility/core distinction.
    auto applyGlAttrs = []() {
#if PIKI_USE_GLES
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
#elif defined(__APPLE__)
        // macOS no ofrece perfil de compatibilidad 3.x: o GL 2.1 o core 3.2+.
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_FLAGS, SDL_GL_CONTEXT_FORWARD_COMPATIBLE_FLAG);
#else
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
#endif
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
        SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 8);
    };
    applyGlAttrs();

    bool retriedGpu = false;
    for (;;) {
        sWindow = SDL_CreateWindow(
            title,
            SDL_WINDOWPOS_CENTERED,
            SDL_WINDOWPOS_CENTERED,
            sWindowWidth,
            sWindowHeight,
            SDL_WINDOW_OPENGL | SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE
#ifdef __ANDROID__
                // Modo inmersivo: SDLActivity oculta la barra de estado y los
                // botones de navegación solo si la ventana es FULLSCREEN.
                | SDL_WINDOW_FULLSCREEN
#endif
        );
        if (sWindow) {
            break;
        }
        printf("[PC Port Error] SDL_CreateWindow failed: %s\n", SDL_GetError());
        fflush(stdout);
#if defined(__linux__) && !defined(__ANDROID__)
        if (!retriedGpu) {
            retriedGpu = true;
            printf("[PC Port] Retrying without NVIDIA EGL/GLX pins\n");
            fflush(stdout);
            pc_gpu_preference_clear();
            SDL_QuitSubSystem(SDL_INIT_VIDEO);
            unsetenv("SDL_VIDEODRIVER");
            if (SDL_InitSubSystem(SDL_INIT_VIDEO) < 0) {
                printf("[PC Port Error] SDL_Init VIDEO retry failed: %s\n", SDL_GetError());
                fflush(stdout);
                return false;
            }
            applyGlAttrs();
            continue;
        }
#endif
        SDL_Quit();
        return false;
    }

    pc_icon_apply(sWindow);
    sGLContext = SDL_GL_CreateContext(sWindow);
    if (!sGLContext) {
#if !PIKI_USE_GLES && !defined(__APPLE__)
        printf("[PC Port Warning] SDL_GL_CreateContext Compatibility Profile failed: %s. Retrying with default profile...\n", SDL_GetError());
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, 0);
        sGLContext = SDL_GL_CreateContext(sWindow);
#elif defined(__APPLE__) && !PIKI_USE_GLES
        // GL 2.1 no puede con el render, así que en macOS no se reintenta.
        printf("[PC Port Error] SDL_GL_CreateContext GL 4.1 core failed: %s\n", SDL_GetError());
#else
        printf("[PC Port Error] SDL_GL_CreateContext ES 3.0 failed: %s\n", SDL_GetError());
#endif
    }

    if (!sGLContext) {
        printf("[PC Port Error] SDL_GL_CreateContext failed: %s\n", SDL_GetError());
        fflush(stdout);
        SDL_DestroyWindow(sWindow);
        SDL_Quit();
        return false;
    }

    SDL_GL_MakeCurrent(sWindow, sGLContext);

    // Frame pacing is handled below against the GameCube VI clock. Combining
    // driver VSync with that limiter caused some compositor/Mesa paths to wait
    // two or three refreshes (the world map spent ~51 ms in swap alone).
    SDL_GL_SetSwapInterval(0);
    
    // Enable relative mouse mode for cursor control
    // We'll toggle this with a key press (e.g., Tab) or when the game starts
    // For now, start with relative mode OFF for menu navigation
    sMouseRelativeMode = false;
    SDL_SetRelativeMouseMode(SDL_FALSE);
    
    // Center mouse cursor initially
    sMouseCenterX = sWindowWidth / 2;
    sMouseCenterY = sWindowHeight / 2;
    SDL_WarpMouseInWindow(sWindow, sMouseCenterX, sMouseCenterY);
    
    SDL_DisplayMode displayMode {};
    const int display = SDL_GetWindowDisplayIndex(sWindow);
    if (display >= 0 && SDL_GetCurrentDisplayMode(display, &displayMode) == 0
        && displayMode.refresh_rate > 0) {
        sTargetRefreshRate = displayMode.refresh_rate;
    }
    if (const char* value = std::getenv("PIKMIN_REFRESH_RATE")) {
        const double requested = strtod(value, nullptr);
        if (requested >= 20.0 && requested <= 1000.0) sTargetRefreshRate = requested;
    }
    printf("[PC Port] Target refresh rate: %.2f Hz\n", sTargetRefreshRate);

    // Mandos Xbox 360 por USB, que macOS no expone como HID (solo con libusb).
    pc_xinput_usb_init();

    // Check for connected controllers
    for (int i = 0; i < SDL_NumJoysticks(); ++i) {
        pc_controller_open_slot(i);
    }

    // SDL turns text input on when video starts, and on macOS that lets a held
    // key open the accent picker during gameplay (sdl2-compat does not hide
    // it). Text fields turn it on while they are open. Focus can turn it back
    // on, so each poll stops it again unless a field asked for it.
    SDL_StopTextInput();

    printf("[PC Port] SDL2 window and GL context initialized successfully (%dx%d)\n", sWindowWidth, sWindowHeight);
    return true;
}

#if !PIKI_P2_HOST
#include "audio/pc_audio.h"
#endif
#if defined(PIKI_PC_PORT) && defined(PIKI_PC_SETTINGS_MENU)
#include "settings/pc_settings.h"
#endif

// Vuelca el estado de un mando SDL sobre un pad GC. Devuelve true si el mando
// se está usando (para decidir entre iconos de teclado y de mando).
// Free Camera se queda el stick derecho, pero el mapa lo necesita para el
// zoom (issue #76): se guarda aquí el eje vertical aunque no llegue al pad.
static float sFreeCamSubY[2] = { 0.0f, 0.0f };
extern "C" float pc_window_free_camera_sub_y_for(int player) { return sFreeCamSubY[player == 1 ? 1 : 0]; }
extern "C" float pc_window_free_camera_sub_y(void) { return sFreeCamSubY[0]; }

extern "C" void pc_window_add_cursor_delta(float dx, float dy);
static bool pc_window_read_gamepad(SDL_GameController* ctl, u16& button, s8& stickX, s8& stickY,
                                   s8& substickX, s8& substickY, u8& triggerL, u8& triggerR, bool& swarmHeld)
{
    int bindings[PC_KEY_ACT_COUNT];
    for (int action = 0; action < PC_KEY_ACT_COUNT; ++action)
        bindings[action] = pc_window_get_gamepad_binding(action);
    auto boundButtonPressed = [ctl, &bindings](int action) {
        return pc_window_gamepad_bind_held(ctl, bindings[action]);
    };
    if (boundButtonPressed(PC_KEY_ACT_A)) button |= PAD_BUTTON_A;
    if (boundButtonPressed(PC_KEY_ACT_B)) button |= PAD_BUTTON_B;
    if (boundButtonPressed(PC_KEY_ACT_X)) button |= PAD_BUTTON_X;
    if (boundButtonPressed(PC_KEY_ACT_Y)) button |= PAD_BUTTON_Y;
    if (boundButtonPressed(PC_KEY_ACT_Z)) button |= PAD_TRIGGER_Z;
    if (boundButtonPressed(PC_KEY_ACT_L)) {
        button |= PAD_TRIGGER_L;
        triggerL = 255;
    }
    if (boundButtonPressed(PC_KEY_ACT_R)) {
        button |= PAD_TRIGGER_R;
        triggerR = 255;
    }
    if (boundButtonPressed(PC_KEY_ACT_START)) button |= PAD_BUTTON_START;

    if (boundButtonPressed(PC_KEY_ACT_DPAD_UP))    button |= PAD_BUTTON_UP;
    if (boundButtonPressed(PC_KEY_ACT_DPAD_DOWN))  button |= PAD_BUTTON_DOWN;
    if (boundButtonPressed(PC_KEY_ACT_DPAD_LEFT))  button |= PAD_BUTTON_LEFT;
    if (boundButtonPressed(PC_KEY_ACT_DPAD_RIGHT)) button |= PAD_BUTTON_RIGHT;

    // Triggers
    Sint16 axisL = SDL_GameControllerGetAxis(ctl, SDL_CONTROLLER_AXIS_TRIGGERLEFT);
    Sint16 axisR = SDL_GameControllerGetAxis(ctl, SDL_CONTROLLER_AXIS_TRIGGERRIGHT);
    const int axisDeadZone = sStickDeadZone * 256;
    const bool leftRemapped = pc_gamepad_axis_is_mapped_elsewhere(
        bindings, PC_KEY_ACT_COUNT, SDL_CONTROLLER_AXIS_TRIGGERLEFT, PC_KEY_ACT_L);
    const bool rightRemapped = pc_gamepad_axis_is_mapped_elsewhere(
        bindings, PC_KEY_ACT_COUNT, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, PC_KEY_ACT_R);
    if (!leftRemapped && axisL > axisDeadZone) {
        triggerL = (u8)(axisL / 128);
        if (axisL > 30000) button |= PAD_TRIGGER_L;
    }
    if (!rightRemapped && axisR > axisDeadZone) {
        triggerR = (u8)(axisR / 128);
        if (axisR > 30000) button |= PAD_TRIGGER_R;
    }

    // Left Stick
    int lx = SDL_GameControllerGetAxis(ctl, SDL_CONTROLLER_AXIS_LEFTX);
    int ly = SDL_GameControllerGetAxis(ctl, SDL_CONTROLLER_AXIS_LEFTY);
    if (sStickInvert & 1) lx = -lx;
    if (sStickInvert & 2) ly = -ly;
    if (abs(lx) > axisDeadZone) stickX = pc_pad_axis_from_sdl(lx);
    if (abs(ly) > axisDeadZone) stickY = pc_pad_axis_from_sdl(-ly); // SDL Y-down to GC Y-up

    // Right Stick (C-Stick)
    int rx = SDL_GameControllerGetAxis(ctl, SDL_CONTROLLER_AXIS_RIGHTX);
    int ry = SDL_GameControllerGetAxis(ctl, SDL_CONTROLLER_AXIS_RIGHTY);
    if (sCStickInvert & 1) rx = -rx;
    if (sCStickInvert & 2) ry = -ry;
    // Mod "Free Camera": the right stick orbits instead of pushing the squad,
    // the way Pikmin 3 rearranged it. The squad moves to the Swarm button,
    // which has no default on the pad: every D-pad direction is already a
    // Pikmin 2 action (sprays, maturity and colour of the held Pikmin), so it
    // is left for the player to bind.
    //
    // Esquema Switch: el stick derecho es siempre la cámara (como Free Camera,
    // pero solo para el mando) y arriba/abajo cambia la altura (un toque de Z
    // por empujón). Mantener "Swarm with right stick" (L) lo devuelve al swarm
    // en cualquier esquema; con el mod Charge, un toque de ese botón sin mover
    // el stick lanza la carga.
    const int pl = sInputPlayer == 1 ? 1 : 0;
    const bool switchScheme = sPadScheme == PC_PAD_SCHEME_SWITCH;
    const bool swarmStick = boundButtonPressed(PC_KEY_ACT_SWARM_STICK);
    // Mantener "Aim cursor with right stick": el stick derecho apunta el cursor.
    const bool aimStick = !swarmStick && (sRsAimMode == PC_RS_AIM_ALWAYS
        || (sRsAimMode == PC_RS_AIM_HOLD && boundButtonPressed(PC_KEY_ACT_AIM_STICK)));
    static bool sSwarmStickWasDown[2] = { false, false };
    static bool sSwarmStickMoved[2]   = { false, false };
    static bool sCamHeightArmed[2]    = { true, true };
    if (swarmStick && !sSwarmStickWasDown[pl]) sSwarmStickMoved[pl] = false;
    sFreeCamSubY[sInputPlayer] = 0.0f;
    if (aimStick) {
        // Unos 12 px por muestra a fondo por la sensibilidad propia (Right
        // Stick Aim Sensitivity), como si fuera el ratón: el juego lo suma al cursor.
        const float k = 12.0f * sRsAimSens;
        const float ax = abs(rx) > axisDeadZone ? (float)rx / 32767.0f : 0.0f;
        const float ay = abs(ry) > axisDeadZone ? (float)ry / 32767.0f : 0.0f;
        if (ax != 0.0f || ay != 0.0f) pc_window_add_cursor_delta(ax * k, ay * k);
    } else if ((switchScheme || pc_settings_get_free_camera()) && !swarmStick) {
        if (abs(ry) > axisDeadZone) sFreeCamSubY[sInputPlayer] = pc_pad_axis_from_sdl(-ry) / 72.0f;
        if (abs(rx) > axisDeadZone) {
            pc_window_add_camera_drag(-(float)rx / 32767.0f * 0.02f * pc_settings_get_free_camera_pad_scale());
        }
        if (switchScheme) {
            if (abs(ry) > 24000 && abs(ry) > abs(rx) && sCamHeightArmed[pl]) {
                button |= PAD_TRIGGER_Z;
                sCamHeightArmed[pl] = false;
            } else if (abs(ry) < 12000) {
                sCamHeightArmed[pl] = true;
            }
        }
    } else {
        if (abs(rx) > axisDeadZone) substickX = pc_pad_axis_from_sdl(rx);
        if (abs(ry) > axisDeadZone) substickY = pc_pad_axis_from_sdl(-ry);
        if (swarmStick && (abs(rx) > 12000 || abs(ry) > 12000)) sSwarmStickMoved[pl] = true;
    }
    if (!swarmStick && sSwarmStickWasDown[pl] && !sSwarmStickMoved[pl] && pc_settings_get_charge())
        sSwarmPending[pl] = true;
    sSwarmStickWasDown[pl] = swarmStick;

    // Tumbarse: en Pikmin 2 es mantener X (un toque de X retira a los Pikmin).
    if (boundButtonPressed(PC_KEY_ACT_LIEDOWN)) button |= PAD_BUTTON_X;
    // Esquema Switch: X con un Pikmin en la mano (A sujeto) cambia su madurez,
    // que en GameCube es la cruceta arriba con el Pikmin en la mano.
    if (switchScheme && (button & PAD_BUTTON_A) && boundButtonPressed(PC_KEY_ACT_X)
        && !boundButtonPressed(PC_KEY_ACT_LIEDOWN)) {
        button &= ~PAD_BUTTON_X;
        button |= PAD_BUTTON_UP;
    }

    // Optional digital bindings for stick directions are merged after the
    // analog axes, so every action exposed by the remapping UI is effective.
    if (boundButtonPressed(PC_KEY_ACT_STICK_LEFT)) stickX = -127;
    if (boundButtonPressed(PC_KEY_ACT_STICK_RIGHT)) stickX = 127;
    if (boundButtonPressed(PC_KEY_ACT_STICK_UP)) stickY = 127;
    if (boundButtonPressed(PC_KEY_ACT_STICK_DOWN)) stickY = -127;
    if (boundButtonPressed(PC_KEY_ACT_CSTICK_LEFT)) substickX = -127;
    if (boundButtonPressed(PC_KEY_ACT_CSTICK_RIGHT)) substickX = 127;
    if (boundButtonPressed(PC_KEY_ACT_CSTICK_UP)) substickY = 127;
    if (boundButtonPressed(PC_KEY_ACT_CSTICK_DOWN)) substickY = -127;
    if (boundButtonPressed(PC_KEY_ACT_SWARM)) swarmHeld = true;

    const int noticeZone = axisDeadZone < 16384 ? 16384 : axisDeadZone;
    return boundButtonPressed(PC_KEY_ACT_A) || boundButtonPressed(PC_KEY_ACT_B)
        || boundButtonPressed(PC_KEY_ACT_X) || boundButtonPressed(PC_KEY_ACT_Y)
        || boundButtonPressed(PC_KEY_ACT_Z) || boundButtonPressed(PC_KEY_ACT_L)
        || boundButtonPressed(PC_KEY_ACT_R) || boundButtonPressed(PC_KEY_ACT_START)
        || boundButtonPressed(PC_KEY_ACT_DPAD_UP) || boundButtonPressed(PC_KEY_ACT_DPAD_DOWN)
        || boundButtonPressed(PC_KEY_ACT_DPAD_LEFT) || boundButtonPressed(PC_KEY_ACT_DPAD_RIGHT)
        || axisL > noticeZone || axisR > noticeZone
        || abs(lx) > noticeZone || abs(ly) > noticeZone
        || abs(rx) > noticeZone || abs(ry) > noticeZone;
}

// Vigilante de cuelgues (pc_main.cpp): el tiempo dentro de SDL_PollEvent no
// cuenta, Android bloquea ahí al pasar a segundo plano.
extern "C" void pc_hang_set_in_poll(int inPoll);
static int pc_window_poll_one(SDL_Event* event)
{
    pc_hang_set_in_poll(1);
    const int got = SDL_PollEvent(event);
    pc_hang_set_in_poll(0);
    return got;
}

void pc_window_poll_events(PADStatus* pad) {
    pc_window_keep_text_input_off();
    pc_xinput_usb_update();
#if PIKI_P2_HOST
    static Uint32 pointerTickAt = 0;
    if (pad && SDL_GetTicks() - pointerTickAt >= 16) {
        pointerTickAt = SDL_GetTicks();
        pc_pointer_tick();
    }
    // Port-drawn prompts (new game, player count...) are pointer menus too.
    if (pc_settings_prompt_active()) pc_pointer_claim();
    static bool pointerWasClaimed = false;
    const bool pointerClaimed = pc_pointer_claimed();
    if (pointerClaimed != pointerWasClaimed && !sSettingsMenuOpen) {
        // The click that focuses a pointer menu must also reach its target.
        SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, pointerClaimed ? "1" : "0");
        SDL_SetRelativeMouseMode(!pointerClaimed && sMouseRelativeMode ? SDL_TRUE : SDL_FALSE);
        SDL_ShowCursor(pointerClaimed ? SDL_ENABLE : SDL_DISABLE);
        sMouseCursorDeltaX = sMouseCursorDeltaY = 0.0f;
    }
    pointerWasClaimed = pointerClaimed;
    static SDL_Cursor* pointerArrow = nullptr;
    static SDL_Cursor* pointerHand = nullptr;
    static int pointerShape = -1;
    const int wantedShape = !sSettingsMenuOpen && pc_pointer_hand() ? 1 : 0;
    if (pointerShape != wantedShape) {
        if (!pointerArrow) pointerArrow = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_ARROW);
        if (!pointerHand) pointerHand = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_HAND);
        SDL_Cursor* cursor = wantedShape ? pointerHand : pointerArrow;
        if (cursor) SDL_SetCursor(cursor);
        pointerShape = wantedShape;
    }
#endif
#if PIKI_P2_HOST
    // Pikmin 2: el audio lo pauta la cola de SDL desde VIWaitForRetrace.
#elif PIKI_USE_JAUDIO
    PikiJAudioTick();
#else
    pc_audio_tick();
#endif

    SDL_Event event;
    while (pc_window_poll_one(&event)) {
#if PIKI_P2_HOST
        if ((event.type == SDL_KEYDOWN && !event.key.repeat) || event.type == SDL_CONTROLLERBUTTONDOWN)
            pc_pointer_disarm_hover();
#endif
        if (event.type == SDL_KEYDOWN || event.type == SDL_KEYUP) {
            pc_menu_pad_note_enter(sEnterLatch, event.key.keysym.scancode, event.key.keysym.sym,
                                   event.type == SDL_KEYDOWN);
        }
        switch (event.type) {
            case SDL_QUIT:
                sShouldClose = true;
                break;
#ifdef __ANDROID__
            // Ciclo de vida de la actividad. SDL bloquea el bucle mientras la
            // app está en segundo plano (SDL_ANDROID_BLOCK_ON_PAUSE) y pausa el
            // audio por su cuenta; aquí sólo queda dejar constancia y cerrar
            // limpiamente cuando el sistema lo pide. Si el contexto GL se
            // perdiera (SDL_RENDER_DEVICE_RESET) habría que recrear texturas y
            // shaders; queda registrado para verlo en un dispositivo real.
            case SDL_APP_TERMINATING:
                printf("[Android] app terminating\n");
                sShouldClose = true;
                break;
            case SDL_APP_WILLENTERBACKGROUND:
                printf("[Android] entering background\n");
                break;
            case SDL_APP_DIDENTERFOREGROUND:
                printf("[Android] back in foreground\n");
                // La superficie puede ser nueva: repetir la geometría.
                pc_android_reapply_surface();
                break;
            case SDL_RENDER_DEVICE_RESET:
                printf("[Android] WARNING: GL context was lost; GPU resources are stale\n");
                break;
            case SDL_APP_LOWMEMORY:
                printf("[Android] WARNING: low memory\n");
                break;
#endif
#if PIKI_P2_HOST && defined(PIKI_PC_PORT) && defined(PIKI_PC_SETTINGS_MENU)
            case SDL_TEXTINPUT:
                pc_settings_text_input(event.text.text);
                break;
#endif
#if PIKI_PC_TOUCH
            case SDL_FINGERDOWN:
            case SDL_FINGERMOTION:
            case SDL_FINGERUP: {
                // SDL normaliza a 0..1 sobre la ventana; la capa trabaja en
                // píxeles de la superficie dibujable, que en Android coincide.
                int dw = 0, dh = 0;
                pc_gfx_get_drawable_size(&dw, &dh);
                const PcTouchPhase phase = event.type == SDL_FINGERDOWN ? PC_TOUCH_DOWN
                                         : event.type == SDL_FINGERUP ? PC_TOUCH_UP : PC_TOUCH_MOVE;
                pc_touch_on_finger((long long)event.tfinger.fingerId, phase,
                                   event.tfinger.x * (float)dw, event.tfinger.y * (float)dh);
                break;
            }
#endif
#if PIKI_P2_HOST
            case SDL_MOUSEMOTION:
                if (event.motion.which != SDL_TOUCH_MOUSEID && pc_pointer_claimed() && !sSettingsMenuOpen) {
                    int w = 0, h = 0;
                    if (sWindow) SDL_GetWindowSize(sWindow, &w, &h);
                    if (w > 0 && h > 0) pc_pointer_move(float(event.motion.x) / w, float(event.motion.y) / h);
                    if ((event.motion.state & SDL_BUTTON_LMASK) && w > 0 && h > 0)
                        pc_pointer_add_drag(float(event.motion.xrel) / w, float(event.motion.yrel) / h);
                }
                break;
#endif
            case SDL_MOUSEBUTTONDOWN:
            case SDL_MOUSEBUTTONUP:
                // A finger is also a mouse event. Leave that out of the press
                // mask: F1 and the other prompts take the mask, and a menu
                // reads it as A or B. The touch layer already has the finger.
                // A physical mouse, on the desktop or on Android, still counts,
                // including a click that is up again before the next sample.
                pc_menu_pad_note_mouse_button(sRealMouseButtons, sMousePressedMask,
                                              event.button.which, event.button.button,
                                              event.type == SDL_MOUSEBUTTONDOWN);
#if PIKI_P2_HOST
                if (event.type == SDL_MOUSEBUTTONDOWN && event.button.which != SDL_TOUCH_MOUSEID
                    && event.button.button == SDL_BUTTON_LEFT && pc_pointer_claimed() && !sSettingsMenuOpen) {
                    int w = 0, h = 0;
                    if (sWindow) SDL_GetWindowSize(sWindow, &w, &h);
                    if (w > 0 && h > 0) {
                        const float nx = float(event.button.x) / w, ny = float(event.button.y) / h;
                        // A button plate takes the click first and presses its pad button.
                        if (!pc_plate_click(nx, ny)) {
                            pc_pointer_post(nx, ny);
                        } else if (pc_settings_prompt_active()) {
                            // Port prompts read their buttons from the settings layer, not the pad.
                            pc_settings_touch_buttons(pc_pointer_take_buttons());
                        }
                    }
                }
                if (event.type == SDL_MOUSEBUTTONDOWN && event.button.which != SDL_TOUCH_MOUSEID
                    && event.button.button == SDL_BUTTON_LEFT && pc_settings_prompt_active()) {
                    int w = 0, h = 0;
                    if (sWindow) SDL_GetWindowSize(sWindow, &w, &h);
                    if (w > 0 && h > 0) pc_settings_touch_tap(float(event.button.x) / w, float(event.button.y) / h);
                }
#endif
                if (event.type != SDL_MOUSEBUTTONDOWN)
                    break;
                if (event.button.which != SDL_TOUCH_MOUSEID && event.button.button >= 1 && event.button.button <= 8)
                    sPadMousePressed |= SDL_BUTTON(event.button.button);
                // Issue #52: Escape (or the OS) can drop the mouse out of
                // relative mode, which froze the cursor until the option was
                // toggled. A click in the window takes it back.
                if (!sSettingsMenuOpen && !pc_pointer_claimed() && effectiveControlMode() == PC_CONTROL_MOUSE_CURSOR && !sMouseRelativeMode
                    && event.button.which != SDL_TOUCH_MOUSEID) {
                    sMouseRelativeMode = true;
                    SDL_SetRelativeMouseMode(SDL_TRUE);
                    int dummyX, dummyY;
                    SDL_GetRelativeMouseState(&dummyX, &dummyY);
                    sMouseCursorDeltaX = 0.0f;
                    sMouseCursorDeltaY = 0.0f;
                }
                break;
            case SDL_MOUSEWHEEL: {
                // SDL reports natural-scroll flipping through the direction
                // field; undo it so a notch away from the user is always
                // positive regardless of the system setting.
                int steps = event.wheel.y;
                if (event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED) {
                    steps = -steps;
                }
                sMouseWheelSteps += steps;
                break;
            }
            case SDL_WINDOWEVENT:
                if (event.window.event == SDL_WINDOWEVENT_RESIZED || 
                    event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                    sWindowWidth = event.window.data1;
                    sWindowHeight = event.window.data2;
                }
                // Clear mouse deltas on focus loss/gain to prevent stale input
                if (event.window.event == SDL_WINDOWEVENT_FOCUS_LOST ||
                    event.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) {
                    sMouseCursorDeltaX = 0.0f;
                    sMouseCursorDeltaY = 0.0f;
                }
                // The matching button-up can be dropped when the window loses focus.
                if (event.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
                    sRealMouseButtons = 0;
                    sEnterLatch.down = false;
                }
                // Some platforms release the relative-mode grab while the
                // window is unfocused; put it back on return (issue #52).
                if (event.window.event == SDL_WINDOWEVENT_FOCUS_GAINED && !sSettingsMenuOpen) {
                    SDL_SetRelativeMouseMode(sMouseRelativeMode && !pc_pointer_claimed() ? SDL_TRUE : SDL_FALSE);
                }
                break;
            case SDL_CONTROLLERDEVICEADDED:
                pc_controller_open_slot(event.cdevice.which);
                break;
            case SDL_JOYDEVICEADDED: // sin mapeo no llega CONTROLLERDEVICEADDED; queda en el log (#213)
                pc_controller_open_slot(event.jdevice.which);
                break;
            case SDL_CONTROLLERDEVICEREMOVED:
                pc_controller_close_instance(event.cdevice.which);
                break;
            case SDL_CONTROLLERBUTTONDOWN:
                pc_auto_promote_pad(event.cbutton.which);
                sLastPressKind = PC_INPUT_DEV_GAMEPAD;
                sLastPressId   = event.cbutton.which;
                sLastPressSerial++;
                break;
            case SDL_KEYDOWN:
                if (!event.key.repeat && event.key.keysym.scancode != SDL_SCANCODE_ESCAPE) {
                    sLastPressKind = PC_INPUT_DEV_KEYBOARD;
                    sLastPressId   = -1;
                    sLastPressSerial++;
                }
                // Toggle relative mouse mode with Tab key
                if (event.key.keysym.scancode == SDL_SCANCODE_TAB
                    && effectiveControlMode() == PC_CONTROL_MOUSE_CURSOR && !sSettingsMenuOpen && !pc_pointer_claimed()) {
                    sMouseRelativeMode = !sMouseRelativeMode;
                    SDL_SetRelativeMouseMode(sMouseRelativeMode ? SDL_TRUE : SDL_FALSE);
                    // Clear mouse deltas on relative mode toggle
                    sMouseCursorDeltaX = 0.0f;
                    sMouseCursorDeltaY = 0.0f;
                    if (!sMouseRelativeMode) {
                        // Re-center mouse when exiting relative mode
                        warpMouseToCentre();
                                        } else {
                        // Consume any pending relative mouse motion on mode entry
                        int dummyX, dummyY;
                        SDL_GetRelativeMouseState(&dummyX, &dummyY);
                    }
                    printf("[PC Port] Mouse relative mode: %s\n", sMouseRelativeMode ? "ON" : "OFF");
                }
                // Escape key exits relative mode (for menus)
                if (event.key.keysym.scancode == SDL_SCANCODE_ESCAPE && sMouseRelativeMode && !pc_pointer_claimed()) {
                    sMouseRelativeMode = false;
                    SDL_SetRelativeMouseMode(SDL_FALSE);
                    // Clear mouse deltas on escape
                    sMouseCursorDeltaX = 0.0f;
                    sMouseCursorDeltaY = 0.0f;
                    warpMouseToCentre();
                                    printf("[PC Port] Mouse relative mode: OFF (Escape)\n");
                }
#if PIKI_P2_HOST
                // Pikmin 2: F11 alterna ventana <-> pantalla completa (atajo; lo persistente va en F1).
                if (event.key.keysym.scancode == SDL_SCANCODE_F11 && !event.key.repeat) {
                    const int next = pc_window_get_display_mode() == PC_WINDOW_FULLSCREEN_WINDOWED
                                         ? PC_WINDOW_FULLSCREEN_BORDERLESS
                                         : PC_WINDOW_FULLSCREEN_WINDOWED;
                    pc_window_set_display_mode(next);
                }
#endif
#if PIKI_P2_HOST
                // DEBUG: F4 alterna 30/60 FPS en caliente (comparar el ritmo de enemigos y HUD).
                if (event.key.keysym.scancode == SDL_SCANCODE_F4 && !event.key.repeat) {
                    const int mode = pc_settings_debug_toggle_fps_mode();
                    printf("[PC DBG] F4: %s\n", mode ? "60 FPS" : "30 FPS (original)");
                }
                // DEBUG: F9 fuerza el fin del dia (lo consume GameSystem::update).
                if (event.key.keysym.scancode == SDL_SCANCODE_F9 && !event.key.repeat) {
                    sDebugDayEndRequested = true;
                    sDebugDayEndRequestMs = SDL_GetTicks();
                    printf("[PC DBG] F9: forzando fin del dia\n");
                }
#endif
                // Cycle control modes with F2 key
                if (event.key.keysym.scancode == SDL_SCANCODE_F2 && !sSettingsMenuOpen) {
                    pc_window_set_control_mode((sControlMode + 1) % 2);
                    const char* modeNames[] = {"Classic", "Mouse Cursor"};
                    printf("[PC Port] Control mode: %s\n", modeNames[sControlMode]);
                }
                break;
        }
    }

    pc_text_update_input(sEnterLatch.down);
    if (!pad) return;

    // Reset pad status for Channel 0
    memset(&pad[0], 0, sizeof(PADStatus));
    pad[0].err = PAD_ERR_NONE;

    // Remaining pads set as no controller
    for (int i = 1; i < PAD_MAX_CONTROLLERS; i++) {
        pad[i].err = PAD_ERR_NO_CONTROLLER;
    }

    const Uint8* state = SDL_GetKeyboardState(NULL);
    // Bindings may name a mouse button (issue #42). SDL_GetMouseState also
    // reports a finger, so mouse-button bindings use the real-mouse mask.
    // Un clic que sube antes de esta muestra (clics rápidos para lanzar,
    // issue #165) cuenta como pulsado en ella; la siguiente lo ve soltado.
    if (pc_pointer_claimed()) sMousePressedMask &= ~SDL_BUTTON(SDL_BUTTON_LEFT);
    const Uint32 boundMouse = (sRealMouseButtons | sPadMousePressed) & (pc_pointer_claimed() ? ~SDL_BUTTON(SDL_BUTTON_LEFT) : ~0u);
    sPadMousePressed = 0;
    // La segunda tecla con un clic solo cuenta fuera de Classic, como los clics
    // fijos que sustituye (en Classic el ratón no juega).
    const bool mouseSecondOk = effectiveControlMode() != PC_CONTROL_CLASSIC;
    auto held = [&](int action) {
        if (pc_window_binding_held(sKeyBindings[action], state, boundMouse)) return true;
        const int second = sKeyBindings2[action];
        if (pc_bind_is_mouse(second) && !mouseSecondOk) return false;
        return pc_window_binding_held(second, state, boundMouse);
    };

    u16 button = 0;
    s8  stickX = 0;
    s8  stickY = 0;
    s8  substickX = 0;
    s8  substickY = 0;
    u8  triggerL = 0;
    u8  triggerR = 0;

    initKeyBindings();

    // ── Keyboard Mapping (configurable) ──
    // Mod "Free Camera": con ratón la cámara gira empujando el cursor más
    // allá de su límite (Navi), así que B ya no se reserva para girar.
    const int bindB1 = sKeyBindings[PC_KEY_ACT_B], bindB2 = sKeyBindings2[PC_KEY_ACT_B];
    const bool bKeyHeld = (!pc_bind_is_mouse(bindB1) && pc_window_binding_held(bindB1, state, boundMouse))
                       || (!pc_bind_is_mouse(bindB2) && pc_window_binding_held(bindB2, state, boundMouse));

    if (held(PC_KEY_ACT_A))        button |= PAD_BUTTON_A;
    if (held(PC_KEY_ACT_LIEDOWN))  button |= PAD_BUTTON_X; // tumbarse = mantener X
    const bool bMouseHeld = (pc_bind_is_mouse(bindB1) && pc_window_binding_held(bindB1, state, boundMouse))
                         || (pc_bind_is_mouse(bindB2) && mouseSecondOk && pc_window_binding_held(bindB2, state, boundMouse));
    if (bMouseHeld || bKeyHeld) button |= PAD_BUTTON_B;
    if (held(PC_KEY_ACT_X))        button |= PAD_BUTTON_X;
    if (held(PC_KEY_ACT_Y))        button |= PAD_BUTTON_Y;
    if (held(PC_KEY_ACT_Z))        button |= PAD_TRIGGER_Z;
    // Enter is Start. A Mac portable reports that key as KP_ENTER, and text
    // input can leave it out of the state array, so the binding matches every
    // physical Enter, not only SDL_SCANCODE_RETURN.
    const bool enterDown = pc_menu_pad_enter_down(
        state && state[SDL_SCANCODE_RETURN] != 0,
        state && state[SDL_SCANCODE_KP_ENTER] != 0,
        state && state[SDL_SCANCODE_RETURN2] != 0,
        sEnterLatch.down);
    auto startBindingHeld = [&](int bind) {
        return pc_menu_pad_start_binding_down(bind, pc_window_binding_held(bind, state, boundMouse), enterDown);
    };
    if (startBindingHeld(sKeyBindings[PC_KEY_ACT_START]) || startBindingHeld(sKeyBindings2[PC_KEY_ACT_START]))
        button |= PAD_BUTTON_START;

    // D-Pad
    if (held(PC_KEY_ACT_DPAD_UP))    button |= PAD_BUTTON_UP;
    if (held(PC_KEY_ACT_DPAD_DOWN))  button |= PAD_BUTTON_DOWN;
    if (held(PC_KEY_ACT_DPAD_LEFT))  button |= PAD_BUTTON_LEFT;
    if (held(PC_KEY_ACT_DPAD_RIGHT)) button |= PAD_BUTTON_RIGHT;

    // Analog Triggers (Keyboard)
    if (held(PC_KEY_ACT_L)) {
        button |= PAD_TRIGGER_L;
        triggerL = 255;
    }
    if (held(PC_KEY_ACT_R)) {
        button |= PAD_TRIGGER_R;
        triggerR = 255;
    }

    // Main Stick (WASD) - ALWAYS controls Olimar movement
    // In all modes: WASD = movement, mouse = cursor (in mouse modes)
    int dirX = 0, dirY = 0;
    if (held(PC_KEY_ACT_STICK_LEFT))  dirX -= 1;
    if (held(PC_KEY_ACT_STICK_RIGHT)) dirX += 1;
    if (held(PC_KEY_ACT_STICK_UP))    dirY += 1;
    if (held(PC_KEY_ACT_STICK_DOWN))  dirY -= 1;

    // WASD always controls movement stick (Olimar movement)
    stickX = (s8)(dirX * 127);
    stickY = (s8)(dirY * 127);

    // C-Stick (TFGH) - for Pikmin formation control
    int cdirX = 0, cdirY = 0;
    if (held(PC_KEY_ACT_CSTICK_LEFT))  cdirX -= 1;
    if (held(PC_KEY_ACT_CSTICK_RIGHT)) cdirX += 1;
    if (held(PC_KEY_ACT_CSTICK_UP))    cdirY += 1;
    if (held(PC_KEY_ACT_CSTICK_DOWN))  cdirY -= 1;

    substickX = (s8)(cdirX * 127);
    substickY = (s8)(cdirY * 127);

    // Menus share one mapping. Enter, Space and left click accept. Escape,
    // Backspace, right click and mouse Back cancel. Arrows and WASD both move the cursor.
    // Shift never cancels here. Free play keeps the bindings filled in above.
    if (pc_menu_mode_active()) {
        PcMenuPadKeys keys = {};
        auto down = [&](SDL_Scancode sc) { return state[sc] != 0; };
        // Same Enter Space uses: Return, the portable Return key, Return2,
        // or a key event the state array did not record. Menu mode turns it
        // into A and takes Start back off.
        keys.enter     = enterDown;
        keys.kpEnter   = enterDown;
        keys.space     = down(SDL_SCANCODE_SPACE);
        keys.escape    = down(SDL_SCANCODE_ESCAPE);
        keys.backspace = down(SDL_SCANCODE_BACKSPACE);
        keys.shiftL    = down(SDL_SCANCODE_LSHIFT);
        keys.shiftR    = down(SDL_SCANCODE_RSHIFT);
        keys.left      = down(SDL_SCANCODE_LEFT);
        keys.right     = down(SDL_SCANCODE_RIGHT);
        keys.up        = down(SDL_SCANCODE_UP);
        keys.down      = down(SDL_SCANCODE_DOWN);
        keys.keyA      = down(SDL_SCANCODE_A);
        keys.keyD      = down(SDL_SCANCODE_D);
        keys.keyW      = down(SDL_SCANCODE_W);
        keys.keyS      = down(SDL_SCANCODE_S);
        // A click shorter than this sample is only in the press mask. Leave
        // that mask alone: pollMenuInput takes it later for F1 and the other
        // prompts, and consume then clears this pad. Both masks omit a finger.
        keys.clickLeft  = !pc_pointer_claimed() && pc_menu_pad_click(sRealMouseButtons, sMousePressedMask, SDL_BUTTON_LEFT);
        keys.clickRight = pc_menu_pad_click(sRealMouseButtons, sMousePressedMask, SDL_BUTTON_RIGHT);
        keys.clickX1    = pc_menu_pad_click(sRealMouseButtons, sMousePressedMask, SDL_BUTTON_X1);
        auto keyBindHeld = [&](int bind) {
            if (bind <= 0 || bind >= SDL_NUM_SCANCODES)
                return false;
            if (bind == SDL_SCANCODE_LSHIFT || bind == SDL_SCANCODE_RSHIFT)
                return false;
            return state[bind] != 0;
        };
        const bool nonShiftB = keyBindHeld(bindB1) || keyBindHeld(bindB2);
        std::uint16_t bits = button;
        std::int8_t sx = stickX;
        std::int8_t sy = stickY;
        pc_menu_pad_apply(keys, true, nonShiftB, sKeyBindings[PC_KEY_ACT_START], sKeyBindings2[PC_KEY_ACT_START], bits, sx, sy);
        button = static_cast<u16>(bits);
        stickX = static_cast<s8>(sx);
        stickY = static_cast<s8>(sy);
    }

    const bool usedKeyboard = button != 0 || dirX != 0 || dirY != 0 || cdirX != 0 || cdirY != 0;
    bool usedGamepad = false;
    sSwarmHeld = held(PC_KEY_ACT_SWARM);
#if PIKI_PC_TOUCH
    sSwarmHeld = sSwarmHeld || pc_touch_swarm_active();
#endif

    {
        // Por jugador: el teclado de quien lo tenga y el mando de cada uno.
        bool lockDown[2] = { false, false }, swarmDown[2] = { false, false }, fpDown[2] = { false, false };
        const int kb = sKeyboardOwner == 1 ? 1 : 0;
        lockDown[kb]  = held(PC_KEY_ACT_LOCKON);
        swarmDown[kb] = sSwarmHeld;
        fpDown[kb]    = held(PC_KEY_ACT_FIRSTPERSON);
        for (int p = 0; p < 2; p++) {
            if (SDL_GameController* ctl = sControllers[p]) {
                lockDown[p] |= pc_window_gamepad_bind_held(ctl, pc_window_get_gamepad_binding(PC_KEY_ACT_LOCKON));
                swarmDown[p] |= pc_window_gamepad_bind_held(ctl, pc_window_get_gamepad_binding(PC_KEY_ACT_SWARM));
                fpDown[p] |= pc_window_gamepad_bind_held(ctl, pc_window_get_gamepad_binding(PC_KEY_ACT_FIRSTPERSON));
                // Esquema Switch con el mod Lock-On: ZL (el L de GameCube) también
                // fija objetivo, si Lock-On no tiene un botón propio.
                if (sPadScheme == PC_PAD_SCHEME_SWITCH && pc_settings_get_lock_on()
                    && pc_window_get_gamepad_binding(PC_KEY_ACT_LOCKON) < 0)
                    lockDown[p] |= pc_window_gamepad_bind_held(ctl, pc_window_get_gamepad_binding(PC_KEY_ACT_L));
            }
            if (lockDown[p] && !sLockOnWasDown[p]) sLockOnPending[p] = true;
            sLockOnWasDown[p] = lockDown[p];
            if (swarmDown[p] && !sSwarmWasDown[p]) sSwarmPending[p] = true;
            sSwarmWasDown[p] = swarmDown[p];
            // Este no se encola: entra y sale de la vista en el acto.
            if (fpDown[p] && !sFirstPersonWasDown[p]) pc_first_person_toggle_for(p);
            sFirstPersonWasDown[p] = fpDown[p];
        }
    }

    // Si el teclado está asignado a P2, lo que se ha leído arriba es suyo:
    // se aparta para el pad 1 y el pad 0 empieza de cero.
    u16 kbButton2 = 0; s8 kbStickX2 = 0, kbStickY2 = 0, kbSubX2 = 0, kbSubY2 = 0; u8 kbTrigL2 = 0, kbTrigR2 = 0;
    bool kbSwarm2 = false;
    if (sKeyboardOwner == 1) {
        kbButton2 = button; kbStickX2 = stickX; kbStickY2 = stickY; kbSubX2 = substickX; kbSubY2 = substickY;
        kbTrigL2 = triggerL; kbTrigR2 = triggerR; kbSwarm2 = sSwarmHeld;
        button = 0; stickX = stickY = substickX = substickY = 0; triggerL = triggerR = 0; sSwarmHeld = false;
    }

    // ── Gamepad Mapping (overrides / merges if controller connected) ──
    sInputPlayer = 0;
    if (sController) {
        usedGamepad = pc_window_read_gamepad(sController, button, stickX, stickY, substickX, substickY,
                                             triggerL, triggerR, sSwarmHeld);
    }
    if (usedGamepad)
        sLastInputIsGamepad = true;
    else if (usedKeyboard)
        sLastInputIsGamepad = false;
    pc_gyro_update(sController, sSettingsMenuOpen, pc_first_person_active() != 0);
    {
        const bool recenterDown = held(PC_KEY_ACT_GYRO_RECENTER)
            || (sController && pc_window_gamepad_bind_held(sController, pc_window_get_gamepad_binding(PC_KEY_ACT_GYRO_RECENTER)));
        if (recenterDown && !sGyroRecenterWasDown && !sSettingsMenuOpen) pc_gyro_request_recenter();
        sGyroRecenterWasDown = recenterDown;
        // Lo que sigue (ratón) es de quien tenga el teclado.
        sInputPlayer = sKeyboardOwner == 1 ? 1 : 0;
    }
#if PIKI_PC_TOUCH
    // La capa táctil se suma al mando: cualquier toque la enseña, y cualquier
    // uso del mando la esconde.
    if (pc_touch_merge_pad(&button, &stickX, &stickY, &substickX, &substickY)) {
        sLastInputIsGamepad = false;
        pc_touch_set_visible(true);
    } else if (usedGamepad) {
        pc_touch_set_visible(false);
    }
#endif
#if PIKI_P2_HOST
    // A pointer menu presses pad A for a click it handled (pc_menu_queue_button).
    button |= pc_pointer_take_buttons();
#endif

    // ── Mouse Input (Virtual Cursor) ──
    // In mouse modes: mouse controls virtual cursor (separate from movement stick)
    // Movement stick (stickX/stickY) comes from WASD or gamepad left stick
    if (effectiveControlMode() != PC_CONTROL_CLASSIC && !pc_pointer_claimed()) {
        int mouseX, mouseY;
        Uint32 mouseState = 0;
        bool isRelative = sMouseRelativeMode;

        // Issue #52: if SDL let go of relative mode behind our back (long
        // idle in a menu, screen lock), the cursor stopped until the option
        // was toggled. Re-assert it while the window has focus.
        if (isRelative && !SDL_GetRelativeMouseMode() && (SDL_GetWindowFlags(sWindow) & SDL_WINDOW_INPUT_FOCUS)) {
            SDL_SetRelativeMouseMode(SDL_TRUE);
            int dummyX, dummyY;
            SDL_GetRelativeMouseState(&dummyX, &dummyY);
        }
        
        if (isRelative) {
            mouseState = SDL_GetRelativeMouseState(&mouseX, &mouseY);

            const float sensitivity = sMouseSensitivity;

            // Mod "First Person": the mouse always looks around (yaw and
            // pitch); the cursor is pinned in front of the view by Navi.
            const bool firstPerson = pc_first_person_active_for(sInputPlayer) != 0;
            if (firstPerson) {
                int winW = sWindowWidth;
                int winH = sWindowHeight;
                SDL_GetWindowSize(sWindow, &winW, &winH);
                if (winW > 0 && mouseX != 0) {
                    pc_window_add_camera_drag(-(float)mouseX / (float)winW * sensitivity);
                }
                if (firstPerson && winH > 0 && mouseY != 0) {
                    pc_window_add_camera_pitch(-(float)mouseY / (float)winH * sensitivity);
                }
                mouseX = 0;
                mouseY = 0;
            }

            // Relative motion is already integral and noise-free.  Publishing
            // every non-zero count preserves fine aiming and avoids a hidden
            // speed-dependent deadzone.
            //
            // The delta accumulates until the consumer takes it: the fixed-step
            // loop polls the pad many times between logical ticks, so clearing
            // here would discard every motion except the last poll's counts.
            // Navi::makeVelocity calls pc_window_clear_mouse_cursor_delta()
            // right after reading, and mode changes clear it explicitly.
            sMouseCursorDeltaX += static_cast<float>(mouseX) * sensitivity;
            sMouseCursorDeltaY += static_cast<float>(mouseY) * sensitivity; // SDL Y-down; converted through the camera basis in navi.cpp

            // Bound the backlog so a stretch without a consumer (menus, loading,
            // a paused section) cannot fling the cursor on the next tick.
            const float kMaxPendingDelta = 4096.0f;
            sMouseCursorDeltaX = std::clamp(sMouseCursorDeltaX, -kMaxPendingDelta, kMaxPendingDelta);
            sMouseCursorDeltaY = std::clamp(sMouseCursorDeltaY, -kMaxPendingDelta, kMaxPendingDelta);
        } else {
            mouseState = SDL_GetMouseState(&mouseX, &mouseY);
            
            // Convert absolute position to relative-like movement. Ask SDL
            // for the real window size: in borderless fullscreen
            // sWindowWidth/Height hold the *windowed* size to restore later,
            // not the desktop size the cursor is measured against, which
            // pinned the virtual cursor off-centre (issue #40).
            int winW = sWindowWidth, winH = sWindowHeight;
            SDL_GetWindowSize(sWindow, &winW, &winH);
            float centerX = winW * 0.5f;
            float centerY = winH * 0.5f;
            float maxRadius = std::min(centerX, centerY) * 0.8f;
            
            float dx = mouseX - centerX;
            float dy = mouseY - centerY;
            float dist = sqrtf(dx*dx + dy*dy);
            
            if (dist > 10.0f) {
                float normX = dx / maxRadius;
                float normY = dy / maxRadius;
                normX = std::clamp(normX, -1.0f, 1.0f);
                normY = std::clamp(normY, -1.0f, 1.0f);
                
                // For absolute mode, directly set virtual cursor
                sVirtualCursorX = (s8)(normX * 127);
                sVirtualCursorY = (s8)(-normY * 127); // Invert Y
            }
        }
        
        // Los clics izquierdo/derecho/central ya no van fijos aquí: son la
        // segunda tecla por defecto de A/B/Z y se pueden cambiar (issue #68).
        (void)mouseState;
    }

    pad[0].button      = button;
    pad[0].stickX     = stickX;
    pad[0].stickY     = stickY;
    pad[0].substickX  = substickX;
    pad[0].substickY  = substickY;
    pad[0].triggerLeft  = triggerL;
    pad[0].triggerRight = triggerR;

    // Pad 1 = segundo mando físico (P2 en cooperativo). Solo mando: nada de
    // teclado, ratón ni táctil.
    sSwarmHeldP2 = kbSwarm2;
    if (sControllers[1] || sKeyboardOwner == 1) {
        u16 b2 = kbButton2; s8 sx2 = kbStickX2, sy2 = kbStickY2, cx2 = kbSubX2, cy2 = kbSubY2; u8 tl2 = kbTrigL2, tr2 = kbTrigR2;
        if (sControllers[1]) {
            sInputPlayer = 1;
            pc_window_read_gamepad(sControllers[1], b2, sx2, sy2, cx2, cy2, tl2, tr2, sSwarmHeldP2);
        }
        pad[1].err          = PAD_ERR_NONE;
        pad[1].button       = b2;
        pad[1].stickX       = sx2;
        pad[1].stickY       = sy2;
        pad[1].substickX    = cx2;
        pad[1].substickY    = cy2;
        pad[1].triggerLeft  = tl2;
        pad[1].triggerRight = tr2;
    }
    sInputPlayer = 0; // fuera del sondeo (táctil), jugador 1
#if defined(PIKI_PC_PORT) && defined(PIKI_PC_SETTINGS_MENU)
    // While the settings menu is open, consume the pad so the game underneath
    // does not react to the same input.
    if (pc_settings_consume_game_input()) {
        for (int i = 0; i < 2; i++) {
            pad[i].button      = 0;
            pad[i].stickX     = 0;
            pad[i].stickY     = 0;
            pad[i].substickX  = 0;
            pad[i].substickY  = 0;
            pad[i].triggerLeft  = 0;
            pad[i].triggerRight = 0;
        }
    }
#endif
}

unsigned int pc_gfx_begin_swap_framebuffer(void);
void pc_gfx_end_swap_framebuffer(unsigned int bound);

void pc_window_swap_buffers(void) {
    if (sWindow) {
#if defined(__APPLE__) || defined(_WIN32)
        // Bind the default framebuffer for presentation, then restore the render target.
        const unsigned int renderTarget = pc_gfx_begin_swap_framebuffer();
#endif
        SDL_GL_SwapWindow(sWindow);
#if defined(__APPLE__) || defined(_WIN32)
        pc_gfx_end_swap_framebuffer(renderTarget);
#endif
        // VSync Off must not retain the software presentation limiter. Game
        // simulation uses the fixed-step scheduler independently.
        if (sVsyncEnabled) {
            // The interval is the game's setFrameClamp: retraces per logical
            // frame against a 60 Hz base, so 1 is 60 Hz and 2 is 30 Hz. The
            // port adds 0 for 120 Hz, which has no 60 Hz divisor. Mirror
            // PcFrameScheduler::deltaForClamp, or the 120 FPS mode simulates
            // at 120 and then presents at 60.
            const auto targetDuration = std::chrono::duration<double>(
                sLogicalRetraceInterval == 0 ? (1.0 / 120.0)
                                             : (sLogicalRetraceInterval / 60.0));
            const auto period = std::chrono::duration_cast<std::chrono::steady_clock::duration>(targetDuration);
            auto now = std::chrono::steady_clock::now();
            if (sNextPresentDeadline.time_since_epoch().count() == 0) {
                sNextPresentDeadline = now + period;
            } else {
                if (now < sNextPresentDeadline) std::this_thread::sleep_until(sNextPresentDeadline);
                now = std::chrono::steady_clock::now();
                do {
                    sNextPresentDeadline += period;
                } while (sNextPresentDeadline <= now);
            }
        } else {
            sNextPresentDeadline = std::chrono::steady_clock::time_point {};
        }
    }
}

int pc_window_take_wheel_steps(void) {
    const int steps = sMouseWheelSteps;
    sMouseWheelSteps = 0;
    return steps;
}

void pc_window_set_swap_interval(int interval) {
    // 0 is meaningful here: it is the port's 120 Hz mode. Only negatives are
    // nonsense.
    if (interval < 0) interval = 1;
    if (sLogicalRetraceInterval == interval) return;
    // Use one pacing mechanism only. SDL_GL_SwapWindow must not add a second,
    // driver-controlled wait on top of the emulated 60 Hz VI interval.
    SDL_GL_SetSwapInterval(0);
    sLogicalRetraceInterval = interval;
    sNextPresentDeadline = std::chrono::steady_clock::time_point {};
}

static void pc_window_apply_monitor_vsync(void) {
    const int wanted = sMonitorVsyncMode && sVsyncEnabled && !sMonitorVsyncFallback ? 1 : 0;
    if (wanted == sDriverSwapInterval) return;
    if (SDL_GL_SetSwapInterval(wanted) == 0) {
        sDriverSwapInterval = wanted;
        return;
    }
    sDriverSwapInterval = 0;
    if (wanted != 0) {
        sMonitorVsyncFallback = true;
        SDL_GL_SetSwapInterval(0);
        printf("[PC Port] Driver VSync unavailable: %s; using software monitor pacing\n", SDL_GetError());
    }
}

void pc_window_set_monitor_vsync_mode(bool enabled) {
    if (enabled != sMonitorVsyncMode) {
        sMonitorVsyncMode = enabled;
        // A genuine mode change is allowed to retry a driver which may now be
        // attached to another display. Repeated setFrameRate calls do not keep
        // defeating the watchdog fallback.
        sMonitorVsyncFallback = false;
    }
    pc_window_apply_monitor_vsync();
}

bool pc_window_monitor_vsync_locked(void) {
    return sMonitorVsyncMode && sVsyncEnabled && !sMonitorVsyncFallback && sDriverSwapInterval == 1;
}

void pc_window_monitor_vsync_fallback(void) {
    if (!sMonitorVsyncMode || sMonitorVsyncFallback) return;
    sMonitorVsyncFallback = true;
    pc_window_apply_monitor_vsync();
}

void pc_window_shutdown(void) {
    pc_xinput_usb_shutdown();
#if !PIKI_P2_HOST
#if PIKI_USE_JAUDIO
    StopAudioThread();
#endif
    pc_audio_shutdown();
#endif
    for (const PcOpenPad& p : sOpenPads)
        SDL_GameControllerClose(p.ctl);
    sOpenPads.clear();
    sControllers[0] = sControllers[1] = nullptr;
    if (sGLContext) {
        SDL_GL_DeleteContext(sGLContext);
        sGLContext = nullptr;
    }
    if (sWindow) {
        SDL_DestroyWindow(sWindow);
        sWindow = nullptr;
    }
    SDL_Quit();
    printf("[PC Port] SDL2 window and GL context shut down\n");
}

bool pc_window_should_close(void) {
    return sShouldClose;
}

void pc_window_request_close(void) {
    sShouldClose = true;
}

int pc_window_get_width(void) {
    return sWindowWidth;
}

int pc_window_get_height(void) {
    return sWindowHeight;
}

// ─── Settings-menu video controls ───

void pc_window_set_display_mode(int mode) {
    if (!sWindow) return;
    Uint32 flags = 0;
    if (mode == PC_WINDOW_FULLSCREEN_EXCLUSIVE) flags = SDL_WINDOW_FULLSCREEN;
    else if (mode == PC_WINDOW_FULLSCREEN_BORDERLESS) flags = SDL_WINDOW_FULLSCREEN_DESKTOP;
    if (SDL_SetWindowFullscreen(sWindow, flags) != 0) {
        snprintf(sLastVideoError, sizeof(sLastVideoError), "fullscreen: %s", SDL_GetError());
    } else {
        sLastVideoError[0] = '\0';
    }
    // The drawable size may change; refresh the cached target refresh rate for
    // the new display index.
    SDL_DisplayMode dm {};
    const int display = SDL_GetWindowDisplayIndex(sWindow);
    if (display >= 0 && SDL_GetCurrentDisplayMode(display, &dm) == 0 && dm.refresh_rate > 0) {
        sTargetRefreshRate = dm.refresh_rate;
    }
}

int pc_window_get_display_index(void) {
    if (!sWindow) return 0;
    const int display = SDL_GetWindowDisplayIndex(sWindow);
    return display >= 0 ? display : 0;
}

int pc_window_get_display_mode(void) {
    if (sWindow) {
        const Uint32 flags = SDL_GetWindowFlags(sWindow);
        if (flags & SDL_WINDOW_FULLSCREEN_DESKTOP) return PC_WINDOW_FULLSCREEN_BORDERLESS;
        if (flags & SDL_WINDOW_FULLSCREEN) return PC_WINDOW_FULLSCREEN_EXCLUSIVE;
    }
    return PC_WINDOW_FULLSCREEN_WINDOWED;
}

void pc_window_set_window_size(int w, int h) {
    if (!sWindow) return;
    if (w <= 0 || h <= 0) return;
#ifdef __ANDROID__
    // Android no implementa SetWindowSize: SDL solo cambia window->w/h, y
    // como GL_GetDrawableSize cae en ese valor, el juego acababa pintado en
    // un rectángulo de WxH en la esquina de la superficie real. Aquí la
    // superficie es siempre la pantalla entera; la "resolución" elegida pasa
    // a ser la del render interno, que el present estira a toda la pantalla
    // respetando la relación de aspecto.
    sWindowWidth = w;
    sWindowHeight = h;
    pc_gfx_set_render_resolution(w, h);
    // La superficie nativa también: presentar a 3216×1440 lo que se dibuja a
    // 2144×960 solo cuesta memoria y blit.
    pc_android_request_surface_size(w, h);
    return;
#endif
    if (SDL_GetWindowFlags(sWindow) & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP)) {
        // Store the desired windowed size but don't fight fullscreen; it is
        // applied when switching back to windowed mode.
        sWindowWidth = w;
        sWindowHeight = h;
        return;
    }
    // Compare with the size asked for last time, not with SDL's size: a display
    // shorter than the window makes the OS shorten it, and SDL then reports the
    // shorter size, which would look like a change on every settings apply.
    const bool sizeChanged = w != sRequestedWidth || h != sRequestedHeight;
    // Read the display before resizing: on Windows and X11, SDL picks it from
    // the window's center, which the resize moves.
    const int display = sizeChanged ? SDL_GetWindowDisplayIndex(sWindow) : -1;
    SDL_SetWindowSize(sWindow, w, h);
    sRequestedWidth = w;
    sRequestedHeight = h;
    if (sizeChanged && display >= 0) {
        // SDL keeps the top-left corner when a window grows, so a window created
        // centered at 1280x720 ends up off-center and past the right edge at a
        // larger size. Re-center it on its own display, inside the usable area
        // (the display minus taskbars, docks and menu bars). SDL_WINDOWPOS_CENTERED
        // would move it to the primary display instead.
        // X11 can report an empty usable area; use the whole display then.
        SDL_Rect area {};
        const bool haveUsable = SDL_GetDisplayUsableBounds(display, &area) == 0 && area.w > 0 && area.h > 0;
        if (haveUsable || SDL_GetDisplayBounds(display, &area) == 0) {
            // SDL_SetWindowPosition places the client area, so center the whole
            // frame and keep the title bar on the usable area. A window larger than
            // the area keeps the frame's top-left corner on it. Backends without
            // border sizes (macOS) count as zero.
            int top = 0, left = 0, bottom = 0, right = 0;
            if (SDL_GetWindowBordersSize(sWindow, &top, &left, &bottom, &right) != 0) {
                top = left = bottom = right = 0;
            }
            SDL_SetWindowPosition(sWindow,
                area.x + left + std::max(0, (area.w - (w + left + right)) / 2),
                area.y + top + std::max(0, (area.h - (h + top + bottom)) / 2));
        }
    }
    sWindowWidth = w;
    sWindowHeight = h;
}

void pc_window_set_refresh_rate(double hz) {
    if (hz >= 20.0 && hz <= 1000.0) sTargetRefreshRate = hz;
}

double pc_window_get_refresh_rate(void) {
    return sTargetRefreshRate;
}

void pc_window_set_vsync_enabled(bool enabled) {
    sVsyncEnabled = enabled;
    pc_window_apply_monitor_vsync();
    sNextPresentDeadline = std::chrono::steady_clock::time_point {};
}

bool pc_window_get_vsync_enabled(void) {
    return sVsyncEnabled;
}

void pc_window_report_error(const char* what) {
    snprintf(sLastVideoError, sizeof(sLastVideoError), "%s", what ? what : "");
}

const char* pc_window_get_last_error(void) {
    return sLastVideoError;
}

SDL_GameController* pc_window_get_controller(void) {
    return sController;
}

SDL_GameController* pc_window_get_controller_p2(void) {
    return sControllers[1];
}

int pc_window_num_gamepads(void) { return (int)sOpenPads.size(); }

int pc_window_get_keyboard_owner(void) { return sKeyboardOwner; }

void pc_window_input_reset_assignment(void) {
    sPlayerDeviceExplicit = false;
    for (int p = 0; p < 2; p++) {
        sPlayerDevice[p].kind = PC_INPUT_DEV_NONE;
        sPlayerDevice[p].id   = -1;
    }
    resolvePlayerPads();
}

void pc_window_input_assign(int player, int kind, int gamepadId) {
    if (player < 0 || player > 1) return;
    sPlayerDeviceExplicit = true;
    sPlayerDevice[player].kind = kind;
    sPlayerDevice[player].id   = kind == PC_INPUT_DEV_GAMEPAD ? gamepadId : -1;
    resolvePlayerPads();
}

int pc_window_input_get_assignment(int player, int* gamepadId) {
    if (player < 0 || player > 1) return PC_INPUT_DEV_NONE;
    if (gamepadId) *gamepadId = sPlayerDevice[player].id;
    return sPlayerDevice[player].kind;
}

const char* pc_window_gamepad_name(int gamepadId) {
    SDL_GameController* ctl = pc_find_open_pad(gamepadId);
    const char* name = ctl ? SDL_GameControllerName(ctl) : nullptr;
    return name ? name : "Controller";
}

bool pc_window_take_button_press(int* kind, int* gamepadId) {
    if (sLastPressSerial == sLastPressTaken) return false;
    sLastPressTaken = sLastPressSerial;
    if (kind) *kind = sLastPressKind;
    if (gamepadId) *gamepadId = sLastPressId;
    return true;
}

void pc_window_discard_button_presses(void) { sLastPressTaken = sLastPressSerial; }

bool pc_window_swarm_held_p2(void) { return sSwarmHeldP2; }

bool pc_window_take_lockon_press_for(int player)
{
    bool& pending  = sLockOnPending[player == 1 ? 1 : 0];
    const bool v   = pending;
    pending        = false;
    return v;
}
bool pc_window_take_swarm_press_for(int player)
{
    bool& pending  = sSwarmPending[player == 1 ? 1 : 0];
    const bool v   = pending;
    pending        = false;
    return v;
}
bool pc_window_take_lockon_press(void) { return pc_window_take_lockon_press_for(0); }
bool pc_window_take_swarm_press(void) { return pc_window_take_swarm_press_for(0); }

void pc_window_request_lockon_press(void) { sLockOnPending[0] = true; }
void pc_window_request_firstperson_press(void) { pc_first_person_toggle(); }
void pc_window_request_charge_press(void) { sSwarmPending[0] = true; }

// Control mode functions
void pc_window_set_control_mode(int mode) {
    if (mode >= PC_CONTROL_CLASSIC && mode <= PC_CONTROL_MOUSE_CURSOR) {
        sControlMode = mode;
        printf("[PC Port] Control mode set to %d\n", mode);

        // Clear mouse deltas on mode transition to avoid consuming accumulated movement
        sMouseCursorDeltaX = 0.0f;
        sMouseCursorDeltaY = 0.0f;

        if (mode == PC_CONTROL_CLASSIC || sSettingsMenuOpen) {
            sMouseRelativeMode = false;
            SDL_SetRelativeMouseMode(SDL_FALSE);
        } else {
            sMouseRelativeMode = true;
            SDL_SetRelativeMouseMode(SDL_TRUE);
            // Consume any pending relative mouse motion on mode entry
            int dummyX, dummyY;
            SDL_GetRelativeMouseState(&dummyX, &dummyY);
        }
    }
}

int pc_window_get_control_mode(void) {
    return effectiveControlMode();
}

void pc_window_set_mouse_sensitivity(float sensitivity) {
    sMouseSensitivity = std::clamp(sensitivity, 0.1f, 10.0f);
}

float pc_window_get_mouse_sensitivity(void) {
    return sMouseSensitivity;
}

void pc_window_set_settings_menu_open(bool open) {
    sSettingsMenuOpen = open;
    
    // Clear mouse deltas on menu state transition
    sMouseCursorDeltaX = 0.0f;
    sMouseCursorDeltaY = 0.0f;
    
    if (open) {
        sMouseRelativeMode = false;
        SDL_SetRelativeMouseMode(SDL_FALSE);
        SDL_ShowCursor(SDL_ENABLE);
        return;
    }

    SDL_ShowCursor(pc_pointer_claimed() ? SDL_ENABLE : SDL_DISABLE);
    sMouseRelativeMode = effectiveControlMode() == PC_CONTROL_MOUSE_CURSOR;
    SDL_SetRelativeMouseMode(sMouseRelativeMode && !pc_pointer_claimed() ? SDL_TRUE : SDL_FALSE);
    
    // Consume any pending relative mouse motion after menu closes
    if (sMouseRelativeMode) {
        int dummyX, dummyY;
        SDL_GetRelativeMouseState(&dummyX, &dummyY);
    }
}

// Virtual cursor getters (used by navi.cpp for mouse-controlled cursor)
extern "C" bool pc_debug_take_dayend_request(void) {
    // Only consumed by GameSystem::startFrame. A press made on the title,
    // in a menu or during a load must not linger and end the day as soon as
    // the next game section starts, so it expires after half a second.
    const bool requested = sDebugDayEndRequested && SDL_GetTicks() - sDebugDayEndRequestMs < 500;
    sDebugDayEndRequested = false;
    return requested;
}

extern "C" s8 pc_window_get_virtual_cursor_x(void) {
    return sVirtualCursorX;
}

extern "C" s8 pc_window_get_virtual_cursor_y(void) {
    return sVirtualCursorY;
}

// Mouse cursor delta getters (for direct mouse input in PC_CONTROL_MOUSE_CURSOR mode)
extern "C" float pc_window_get_mouse_cursor_delta_x(void) {
    return sMouseCursorDeltaX;
}

extern "C" float pc_window_get_mouse_cursor_delta_y(void) {
    return sMouseCursorDeltaY;
}

extern "C" void pc_window_clear_mouse_cursor_delta(void) {
    sMouseCursorDeltaX = 0.0f;
    sMouseCursorDeltaY = 0.0f;
}

extern "C" void pc_window_add_cursor_delta(float dx, float dy) {
    constexpr float kMaxPendingDelta = 4096.0f;
    sMouseCursorDeltaX = std::clamp(sMouseCursorDeltaX + dx, -kMaxPendingDelta, kMaxPendingDelta);
    sMouseCursorDeltaY = std::clamp(sMouseCursorDeltaY + dy, -kMaxPendingDelta, kMaxPendingDelta);
}

extern "C" void pc_window_add_touch_zoom(float delta) {
    sTouchZoomDelta = std::clamp(sTouchZoomDelta + delta, -2.0f, 2.0f);
}

extern "C" float pc_window_take_touch_zoom(void) {
    const float delta = sTouchZoomDelta;
    sTouchZoomDelta = 0.0f;
    return delta;
}

extern "C" void pc_window_add_camera_drag(float normalizedDx) {
    float& drag = sCameraDragP[sInputPlayer];
    drag        = std::clamp(drag + normalizedDx, -1.0f, 1.0f);
}

extern "C" void pc_window_add_camera_drag_for(int player, float normalizedDx) {
    float& drag = sCameraDragP[player == 1 ? 1 : 0];
    drag        = std::clamp(drag + normalizedDx, -1.0f, 1.0f);
}

extern "C" void pc_window_add_camera_pitch(float normalizedDy) {
    float& pitch = sCameraPitchP[sInputPlayer];
    pitch        = std::clamp(pitch + normalizedDy, -1.0f, 1.0f);
}

extern "C" float pc_window_take_camera_pitch_for(int player) {
    float& pitch      = sCameraPitchP[player == 1 ? 1 : 0];
    const float delta = pitch;
    pitch             = 0.0f;
    return delta;
}

extern "C" float pc_window_take_camera_drag_for(int player) {
    float& drag       = sCameraDragP[player == 1 ? 1 : 0];
    const float delta = drag;
    drag              = 0.0f;
    return delta;
}

extern "C" float pc_window_take_camera_pitch(void) { return pc_window_take_camera_pitch_for(0); }

extern "C" float pc_window_take_camera_drag(void) { return pc_window_take_camera_drag_for(0); }
