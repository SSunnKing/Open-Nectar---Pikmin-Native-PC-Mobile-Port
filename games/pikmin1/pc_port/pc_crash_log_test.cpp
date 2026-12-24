// Windows: dónde acaba la salida del juego según cómo se abre. El test se
// relanza a sí mismo como "el juego", con pc_crash.cpp de verdad.
#include "pc_crash.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <windows.h>

extern "C" {
char pc_crash_note[512]; // lo define os_stubs.cpp en el juego
}

static const char kMarker[] = "marca del juego";
static const DWORD kNoWindow = 2; // el juego no tenía ventana de consola
static int sFailures         = 0;

static void check(bool ok, const char* what)
{
	if (ok) return;
	printf("FAIL: %s\n", what);
	sFailures++;
}

// Abre "el juego" como el launcher: consola nueva (spawnGame) o salida por una
// tubería (runAndCapture). Devuelve lo que llegó por la tubería; code es la
// salida del juego (0, o kNoWindow).
static std::string runGame(bool piped, DWORD& code)
{
	code = 1;
	DeleteFileW(L"pikmin.log");

	wchar_t self[MAX_PATH] = L"";
	GetModuleFileNameW(nullptr, self, MAX_PATH);
	std::wstring command = L"\"" + std::wstring(self) + L"\" --game";

	STARTUPINFOW startup {};
	startup.cb          = sizeof(startup);
	startup.dwFlags     = STARTF_USESHOWWINDOW;
	startup.wShowWindow = SW_HIDE;
	HANDLE readEnd = nullptr, writeEnd = nullptr;
	if (piped) {
		SECURITY_ATTRIBUTES inherit { sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE };
		if (!CreatePipe(&readEnd, &writeEnd, &inherit, 0)) {
			check(false, "pipe created");
			return "";
		}
		SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);
		startup.dwFlags |= STARTF_USESTDHANDLES;
		startup.hStdOutput = writeEnd;
		startup.hStdError  = writeEnd;
	}

	PROCESS_INFORMATION process {};
	const BOOL started = CreateProcessW(self, &command[0], nullptr, nullptr, piped ? TRUE : FALSE,
	                                    piped ? CREATE_NO_WINDOW : CREATE_NEW_CONSOLE, nullptr, nullptr, &startup,
	                                    &process);
	if (writeEnd) CloseHandle(writeEnd);
	std::string output;
	if (started) {
		char buffer[256];
		DWORD got = 0;
		while (readEnd && ReadFile(readEnd, buffer, sizeof(buffer), &got, nullptr) && got > 0) output.append(buffer, got);
		check(WaitForSingleObject(process.hProcess, 30000) == WAIT_OBJECT_0 && GetExitCodeProcess(process.hProcess, &code)
		          && (code == 0 || code == kNoWindow),
		      "game exits cleanly");
		CloseHandle(process.hThread);
		CloseHandle(process.hProcess);
	}
	check(started, "game started");
	if (readEnd) CloseHandle(readEnd);
	return output;
}

static bool logHasMarker()
{
	FILE* f = fopen("pikmin.log", "rb");
	if (!f) return false;
	char text[512] = {};
	fread(text, 1, sizeof(text) - 1, f);
	fclose(f);
	return strstr(text, kMarker) != nullptr;
}

int main(int argc, char** argv)
{
	if (argc > 1 && !strcmp(argv[1], "--game")) {
		pc_install_crash_handler();
		printf("%s\n", kMarker);
		return GetConsoleWindow() ? 0 : int(kNoWindow);
	}

	SetEnvironmentVariableW(L"PIKMIN_LOG_TO_FILE", nullptr);

	SetEnvironmentVariableW(L"NECTAR_LAUNCHER", L"nectar-launcher.exe");
	DWORD code = 1;
	runGame(false, code);
	check(logHasMarker(), "from the launcher: output goes to pikmin.log");

	const std::string captured = runGame(true, code);
	check(captured.find(kMarker) != std::string::npos, "piped: output reaches the pipe");
	check(!logHasMarker(), "piped: no pikmin.log");

	SetEnvironmentVariableW(L"NECTAR_LAUNCHER", nullptr);
	// Desde una terminal se imprime allí; sin ventana de consola, como antes, al log.
	runGame(false, code);
	check(logHasMarker() == (code == kNoWindow), "without the launcher: a console keeps the output");

	DeleteFileW(L"pikmin.log");
	if (sFailures) return 1;
	printf("OK\n");
	return 0;
}
