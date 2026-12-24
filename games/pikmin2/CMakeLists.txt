###############################################################################
#  Pikmin 2 PC Port — CMake Build System (Fase 2: entry point nativo)
#
#  Compila la decompilacion de Pikmin 2 (projectPiki/pikmin2, submódulo
#  pikmin2-decomp) nativamente para Linux x86_64, Android y Windows,
#  reemplazando las llamadas al Dolphin SDK por los stubs del port (pc_port).
#
#  Diferencias con el port de Pikmin 1 (Open Nectar):
#    - Pikmin 2 usa JSystem (J3D/J2D/JKernel/...) sobre GX (J3D → GD → GX)
#    - El código del juego está en src/plugProject*U/ (no plugPiki*)
#    - include/types.h usa `typedef long s32`; en el port se fuerza el bloque
#      PIKI_PC_PORT (patch local en el submodulo) con tipos de ancho fijo.
#    - include/Version.h exige exactamente una macro VERSION_<gameID>.
#      Se compila VERSION_GPVP01 (PAL) por defecto.
#
#  Arquitectura (igual que Pikmin 1):
#    pikmin2_legacy   - biblioteca estática: JSystem + código del juego.
#                       Compilada con flags permisivos (Metrowerks-era).
#    pikmin2_pc       - ejecutable de escritorio / .so en Android: la capa
#                       de port (pc_port), conduce los stubs del SDK.
#    pikmin2_decomp_adapter - headers de adaptación forzados (-include).
###############################################################################
cmake_minimum_required(VERSION 3.16)
project(Pikmin2PC VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_C_STANDARD 11)

# ─── Build type ───
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE "RelWithDebInfo" CACHE STRING
        "Build type: Debug, Release, RelWithDebInfo or MinSizeRel" FORCE)
endif()

# ─── Rutas ───
set(PIKMIN2_DECOMP_DIR "${CMAKE_CURRENT_SOURCE_DIR}/pikmin2-decomp")
set(PC_PORT_DIR       "${CMAKE_CURRENT_SOURCE_DIR}/pc_port")
set(ADAPTER_DIR       "${CMAKE_CURRENT_SOURCE_DIR}/pikmin2-decomp-adapter")

if(NOT EXISTS "${PIKMIN2_DECOMP_DIR}/src/plugProjectKandoU")
    message(FATAL_ERROR "Submodulo pikmin2-decomp no encontrado. Ejecuta: git submodule update --init")
endif()

# ─── Opciones ───
# Fase 2: ejecutable pikmin2_pc (pc_main → System/GameFlow). Los stubs Dolphin
# (GX/OS/DVD/PAD) son Fase 3; el enlace puede fallar hasta entonces.
option(PIKMIN2_ENABLE_PORT_LAYER "Compile the pc_port native layer (main + host)" ON)
# PIKMIN_NATIVE_JAUDIO es solo de Pikmin 1 (src/jaudio). Pikmin 2 siempre usa
# JSystem JAS/JAI + pc_dsp_host, así que aquí no hay opción de backend.
option(PIKMIN2_ASAN "Build with AddressSanitizer: catches double free / use-after-free at the instant it happens" OFF)
option(PIKMIN2_TSAN "Build with ThreadSanitizer: data races and lock-order inversions between game, audio and DVD threads" OFF)
include(CTest)

if(ANDROID)
    set(PIKMIN_GLES_DEFAULT ON)
else()
    set(PIKMIN_GLES_DEFAULT OFF)
endif()
option(PIKMIN_GLES "Build with OpenGL ES 3.0 renderer" ${PIKMIN_GLES_DEFAULT})
# Controles táctiles (la misma capa que Pikmin 1: pc_port/touch).
option(PIKMIN_TOUCH "Build the touch control layer" ${PIKMIN_GLES_DEFAULT})
option(NECTAR_ONLINE "Build the experimental direct online co-op layer" OFF)
# Sólo enlaza nectar_net: todavía no hay sesión ni UI. Mejor fallar que dar
# un build que parece online y no lo es.
if(NECTAR_ONLINE)
    message(FATAL_ERROR "Pikmin 2 online adapter not implemented (NECTAR_ONLINE=ON). Reconfigure with -DNECTAR_ONLINE=OFF.")
endif()

# ─── Flags de compilación: código decompilado ───
# Fuerza nuestro header de adaptación ANTES de cualquier include del juego.
set(CLANG_LEGACY_RELAXATIONS
    $<$<CXX_COMPILER_ID:Clang,AppleClang>:-Wno-register>
    $<$<CXX_COMPILER_ID:Clang,AppleClang>:-Wno-address-of-temporary>
    $<$<CXX_COMPILER_ID:Clang,AppleClang>:-Wno-unknown-warning-option>
    # clang no tiene -fpermissive. Estas dos dejan pasar como aviso lo mismo que
    # GCC permite al decomp: punteros a enteros de 32 bits (-fms-extensions) y
    # plantillas que usan tipos aún incompletos (análisis diferido).
    $<$<CXX_COMPILER_ID:Clang,AppleClang>:-fms-extensions>
    $<$<CXX_COMPILER_ID:Clang,AppleClang>:-fdelayed-template-parsing>
    $<$<CXX_COMPILER_ID:Clang,AppleClang>:-Wno-microsoft>
    # trig.h redefine sinf/cosf/sincosf/acosf con la tabla de GameCube. clang
    # los trata como los de libm y llama a la versión exacta: la nave giraba
    # ~0,1° distinto y en Android los capitanes salían fuera de las cabinas.
    $<$<CXX_COMPILER_ID:Clang,AppleClang>:-fno-builtin-sinf>
    $<$<CXX_COMPILER_ID:Clang,AppleClang>:-fno-builtin-cosf>
    $<$<CXX_COMPILER_ID:Clang,AppleClang>:-fno-builtin-sincosf>
    $<$<CXX_COMPILER_ID:Clang,AppleClang>:-fno-builtin-acosf>
)
set(LEGACY_COMPILE_OPTIONS
    -include "${ADAPTER_DIR}/pikmin2_pc_types.h"
    -fsigned-char
    -fpermissive
    ${CLANG_LEGACY_RELAXATIONS}
    -Wno-narrowing
    -Wno-multichar
    -Wno-write-strings
    -Wno-sign-compare
    -Wno-unused-variable
    -Wno-unused-but-set-variable
    -Wno-parentheses
    -Wno-delete-non-virtual-dtor
    -Wno-reorder
    -Wno-switch
    -Wno-format
    -Wno-attributes
    -Wno-comment
    # Decomp-faithful noise. Pointer-truncation casts, -Wint-to-void-pointer-cast,
    # delete-incomplete, dynamic-class-memaccess and uninitialized stay visible
    # (fork #211 item 5). Port code uses NATIVE_COMPILE_OPTIONS and keeps these.
    -Wno-unused-parameter
    -Wno-missing-braces
    -Wno-unused-value
    -Wno-unused-function
    -Wno-unknown-pragmas
    -Wno-unused-label
    -Wno-deprecated-copy
    $<$<CXX_COMPILER_ID:Clang,AppleClang>:-Wno-unknown-escape-sequence>
    $<$<CXX_COMPILER_ID:Clang,AppleClang>:-Wno-invalid-source-encoding>
    $<$<CXX_COMPILER_ID:Clang,AppleClang>:-Wno-mismatched-tags>
    # A non-void function without return is UB: GCC omits the epilogue and
    # control falls into the next symbol (doDrawRuby crash). Never allow it.
    -Werror=return-type
)

# Endurecimiento del código decompilado. El compilador de GameCube no
# aprovechaba el comportamiento indefinido que GCC/Clang -O2 sí aprovechan:
# variables sin inicializar (crash de Armor::StateFail, leía la dirección
# 0x2fc), comprobaciones de this == nullptr, punteros reinterpretados entre
# tipos y overflow con signo. Con estas opciones ese código se compila como
# lo que el juego espera en vez de eliminarse o volverse basura.
include(CheckCXXCompilerFlag)
foreach(flag -fno-strict-aliasing -fno-delete-null-pointer-checks -fwrapv -ftrivial-auto-var-init=zero)
    string(MAKE_C_IDENTIFIER "LEGACY_HAS${flag}" flagVar)
    check_cxx_compiler_flag(${flag} ${flagVar})
    if(${flagVar})
        list(APPEND LEGACY_COMPILE_OPTIONS ${flag})
    endif()
endforeach()

set(NATIVE_COMPILE_OPTIONS
    -include "${ADAPTER_DIR}/pikmin2_pc_types.h"
    -fsigned-char
    -fpermissive
    ${CLANG_LEGACY_RELAXATIONS}
    -Wall
    -Wextra
    -Wno-narrowing
    -Wno-write-strings
    -Wno-sign-compare
    -Wno-unused-variable
    -Wno-parentheses
    -Wno-delete-non-virtual-dtor
    -Wno-reorder
    -Wno-switch
    -Wno-attributes
    -Wno-comment
    -Werror=return-type
)

# ─── Versión del disco y nombres de los targets ───
# Android compila el árbol dos veces (USA y PAL) en el mismo build, como
# Pikmin 1: cada pasada lleva su versión y un sufijo en los targets.
set(PIKMIN_GAME_VERSION "VERSION_GPVP01" CACHE STRING "Disc version (VERSION_GPVE01 USA, VERSION_GPVP01 PAL)")
set(PIKMIN_TARGET_SUFFIX "" CACHE STRING "Suffix for the game targets when the tree is added more than once")
set(P2_LEGACY pikmin2_legacy${PIKMIN_TARGET_SUFFIX})
set(P2_GAME pikmin2_pc${PIKMIN_TARGET_SUFFIX})
if(PIKMIN_GAME_VERSION STREQUAL "VERSION_GPVE01")
    set(P2_OUTPUT_NAME "nectar2")
else()
    set(P2_OUTPUT_NAME "nectar2-pal")
endif()

# __FILE__ (asserts, informes de crash) sin la ruta absoluta de la máquina
# que compila: queda "pikmin2-decomp/...".
add_compile_options("-ffile-prefix-map=${CMAKE_CURRENT_SOURCE_DIR}/=")

# ─── Definiciones de compilacion ───
add_compile_definitions(
    PIKI_PC_PORT=1
    # Capa de host de Pikmin 2: excluye lo exclusivo del port de Pikmin 1
    # (audio pc_audio) en el codigo compartido de pc_port.
    PIKI_P2_HOST=1
    PIKI_PC_SETTINGS_MENU=1
    # J3D hornea materiales y shapes como registros BP/CP/XF (GD + FIFO). Con
    # esta macro los escritores del decomp pliegan punteros LP64 a direcciones
    # físicas y escriben big-endian; pc_gfx los decodifica (ver pc_gfx.cpp).
    PIKI_PC_GXREGS=1
    DTK_CONFIG_NONMATCHING=1
    ${PIKMIN_GAME_VERSION}
    PIKI_USE_DGX=1
    PIKI_USE_GLES=$<BOOL:${PIKMIN_GLES}>
    PIKI_PC_TOUCH=$<BOOL:${PIKMIN_TOUCH}>
    $<$<NOT:$<BOOL:${ANDROID}>>:SDL_MAIN_HANDLED=1>
)

# ─── Include paths ───
# El mini-STL del decomp (include/stl/) y sus cabeceras MSL
# (include/PowerPC_EABI_Support/) se SUSTITUYEN por los shims del adapter,
# que reenvian al STL/libc del sistema. Los shims viven bajo ${ADAPTER_DIR}
# (stl/ y PowerPC_EABI_Support/), por lo que las inclusiones explicitas
# "stl/xxx.h" y "PowerPC_EABI_Support/..." los encuentran primero. Las
# cabeceras genéricas del decomp (Game/, JSystem/, Dolphin/, ...) se listan
# despues; el include/stl original nunca se alcanza porque las rutas con
# prefijo ya estan resueltas por los shims, y las inclusiones desnudas
# (<utility>, <algorithm>...) caen al STL real del sistema.
# Windows: sustitutos de cabeceras POSIX que el port usa para depurar
# (execinfo.h, dlfcn.h). Solo en WIN32; en Linux se usan las del sistema.
if(WIN32)
    include_directories(BEFORE ${ADAPTER_DIR}/win32)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/SDL2-mingw64/include")
        include_directories("${CMAKE_CURRENT_SOURCE_DIR}/third_party/SDL2-mingw64/include"
                            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/SDL2-mingw64/include/SDL2")
    endif()
endif()
include_directories(
    ${ADAPTER_DIR}
    ${PIKMIN2_DECOMP_DIR}/include
    ${PIKMIN2_DECOMP_DIR}/include/Dolphin
    ${PIKMIN2_DECOMP_DIR}/include/Dolphin/GX
    ${PIKMIN2_DECOMP_DIR}/include/Dolphin/OS
    ${PIKMIN2_DECOMP_DIR}/include/Dolphin/GC
    ${PIKMIN2_DECOMP_DIR}/include/Game
    # Personajes del creador de modelos (nectar_assets/nhm.h), como en Pikmin 1.
    ${CMAKE_CURRENT_SOURCE_DIR}/../../libs/nectar_assets/include
)

###############################################################################
#  Fuentes
###############################################################################

# ─── JSystem (compila nativamente; 23 librerías del decomp) ───
file(GLOB J3D_SOURCES            "${PIKMIN2_DECOMP_DIR}/src/JSystem/J3D/*.cpp")
file(GLOB J3DU_SOURCES           "${PIKMIN2_DECOMP_DIR}/src/JSystem/J3DU/*.cpp")
file(GLOB J2D_SOURCES            "${PIKMIN2_DECOMP_DIR}/src/JSystem/J2D/*.cpp")
file(GLOB JFRAMEWORK_SOURCES     "${PIKMIN2_DECOMP_DIR}/src/JSystem/JFramework/*.cpp")
file(GLOB JKERNEL_SOURCES        "${PIKMIN2_DECOMP_DIR}/src/JSystem/JKernel/*.cpp")
file(GLOB JMATH_SOURCES          "${PIKMIN2_DECOMP_DIR}/src/JSystem/JMath/*.cpp")
file(GLOB JPARTICLE_SOURCES      "${PIKMIN2_DECOMP_DIR}/src/JSystem/JParticle/*.cpp")
file(GLOB JSTAGE_SOURCES         "${PIKMIN2_DECOMP_DIR}/src/JSystem/JStage/*.cpp")
file(GLOB JSTUDIO_SOURCES        "${PIKMIN2_DECOMP_DIR}/src/JSystem/JStudio/*.cpp")
file(GLOB JSUPPORT_SOURCES       "${PIKMIN2_DECOMP_DIR}/src/JSystem/JSupport/*.cpp")
file(GLOB JUTILITY_SOURCES       "${PIKMIN2_DECOMP_DIR}/src/JSystem/JUtility/*.cpp")
file(GLOB JGADGET_SOURCES        "${PIKMIN2_DECOMP_DIR}/src/JSystem/JGadget/*.cpp")
file(GLOB JMESSAGE_SOURCES       "${PIKMIN2_DECOMP_DIR}/src/JSystem/JMessage/*.cpp")
file(GLOB JSTUDIO_JAUDIO_SOURCES "${PIKMIN2_DECOMP_DIR}/src/JSystem/JStudio_JAudio/*.cpp")
file(GLOB JSTUDIO_JMESSAGE_SOURCES "${PIKMIN2_DECOMP_DIR}/src/JSystem/JStudio_JMessage/*.cpp")
file(GLOB JSTUDIO_JPARTICLE_SOURCES "${PIKMIN2_DECOMP_DIR}/src/JSystem/JStudio_JParticle/*.cpp")
file(GLOB JSTUDIO_JSTAGE_SOURCES "${PIKMIN2_DECOMP_DIR}/src/JSystem/JStudio_JStage/*.cpp")

# JAudio (motor de audio; compila, la salida llega en fases posteriores)
foreach(jadir JAD JAI JAL JAS JAU dsp)
    file(GLOB JAUDIO_${jadir}_SOURCES "${PIKMIN2_DECOMP_DIR}/src/JSystem/JAudio/${jadir}/*.cpp")
endforeach()

# ─── Código del juego (src/plugProject*U/) ───
file(GLOB GAME_KAISO_SOURCES   "${PIKMIN2_DECOMP_DIR}/src/plugProjectKandoU/*.cpp")
file(GLOB GAME_NISHIMURA_SOURCES "${PIKMIN2_DECOMP_DIR}/src/plugProjectNishimuraU/*.cpp")
file(GLOB GAME_OGAWA_SOURCES   "${PIKMIN2_DECOMP_DIR}/src/plugProjectOgawaU/*.cpp")
file(GLOB GAME_YAMASHITA_SOURCES "${PIKMIN2_DECOMP_DIR}/src/plugProjectYamashitaU/*.cpp")
file(GLOB GAME_HIKINO_SOURCES  "${PIKMIN2_DECOMP_DIR}/src/plugProjectHikinoU/*.cpp")
file(GLOB GAME_MORIMURA_SOURCES "${PIKMIN2_DECOMP_DIR}/src/plugProjectMorimuraU/*.cpp")
file(GLOB GAME_EBISAWA_SOURCES "${PIKMIN2_DECOMP_DIR}/src/plugProjectEbisawaU/*.cpp")
file(GLOB GAME_KONO_SOURCES    "${PIKMIN2_DECOMP_DIR}/src/plugProjectKonoU/*.cpp")

# ─── Módulos de sistema ───
file(GLOB SYSGCU_SOURCES     "${PIKMIN2_DECOMP_DIR}/src/sysGCU/*.cpp")
file(GLOB SYSCOMMON_SOURCES  "${PIKMIN2_DECOMP_DIR}/src/sysCommonU/*.cpp")
file(GLOB SYSTEMBOOT_SOURCES "${PIKMIN2_DECOMP_DIR}/src/sysBootupU/*.cpp")
file(GLOB UTILITY_SOURCES    "${PIKMIN2_DECOMP_DIR}/src/utilityU/*.cpp")

# ─── GD (constructor de display lists, usado por J3D; puro C, compila) ───
file(GLOB GD_SOURCES "${PIKMIN2_DECOMP_DIR}/src/Dolphin/gd/*.c")

# ─── THP (decodificador de video); compila, el audio DTHP es stubeado ───
file(GLOB THP_SOURCES "${PIKMIN2_DECOMP_DIR}/src/Dolphin/thp/*.c")

###############################################################################
#  pikmin2_legacy — biblioteca estática del juego
###############################################################################
set(JSYSTEM_SOURCES
    ${J3D_SOURCES}
    ${J3DU_SOURCES}
    ${J2D_SOURCES}
    ${JFRAMEWORK_SOURCES}
    ${JKERNEL_SOURCES}
    ${JMATH_SOURCES}
    ${JPARTICLE_SOURCES}
    ${JSTAGE_SOURCES}
    ${JSTUDIO_SOURCES}
    ${JSUPPORT_SOURCES}
    ${JUTILITY_SOURCES}
    ${JGADGET_SOURCES}
    ${JMESSAGE_SOURCES}
    ${JSTUDIO_JAUDIO_SOURCES}
    ${JSTUDIO_JMESSAGE_SOURCES}
    ${JSTUDIO_JPARTICLE_SOURCES}
    ${JSTUDIO_JSTAGE_SOURCES}
    ${JAUDIO_JAD_SOURCES}
    ${JAUDIO_JAI_SOURCES}
    ${JAUDIO_JAL_SOURCES}
    ${JAUDIO_JAS_SOURCES}
    ${JAUDIO_JAU_SOURCES}
    ${JAUDIO_dsp_SOURCES}
)

set(GAME_SOURCES
    ${GAME_KAISO_SOURCES}
    ${GAME_NISHIMURA_SOURCES}
    ${GAME_OGAWA_SOURCES}
    ${GAME_YAMASHITA_SOURCES}
    ${GAME_HIKINO_SOURCES}
    ${GAME_MORIMURA_SOURCES}
    ${GAME_EBISAWA_SOURCES}
    ${GAME_KONO_SOURCES}
)

set(SYSTEM_SOURCES
    ${SYSGCU_SOURCES}
    ${SYSCOMMON_SOURCES}
    ${SYSTEMBOOT_SOURCES}
    ${UTILITY_SOURCES}
)

# sysBootupU/sysBootup.cpp defines GameCube main(); the host owns main() in pc_main.cpp.
list(FILTER SYSTEM_SOURCES EXCLUDE REGEX "sysBootupU/sysBootup\\.cpp$")

add_library(${P2_LEGACY} STATIC
    ${JSYSTEM_SOURCES}
    ${GAME_SOURCES}
    ${SYSTEM_SOURCES}
    ${GD_SOURCES}
    ${THP_SOURCES}
)
target_compile_options(${P2_LEGACY} PRIVATE ${LEGACY_COMPILE_OPTIONS})
target_include_directories(${P2_LEGACY} PRIVATE ${PC_PORT_DIR})

message(STATUS "Pikmin 2 legacy sources:")
message(STATUS "  JSystem : ${JSYSTEM_SOURCES}")
message(STATUS "  Game    : ${GAME_SOURCES}")
message(STATUS "  System  : ${SYSTEM_SOURCES}")
message(STATUS "  GD+THP  : ${GD_SOURCES} ${THP_SOURCES}")

###############################################################################
#  pikmin2_pc — entry nativo + stubs Dolphin + renderer GX→GL (Fase 4)
###############################################################################
if(PIKMIN2_ENABLE_PORT_LAYER)
    # Versión y commit en el informe de crash (pikmin2_crash.log): sin ellos
    # no se sabe con qué ejecutable traducir las direcciones del backtrace.
    set(NECTAR_RELEASE_VERSION "unknown")
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../../versions.json")
        file(READ "${CMAKE_CURRENT_SOURCE_DIR}/../../versions.json" NECTAR_VERSIONS_JSON)
        string(REGEX MATCH "\"release\"[ \t]*:[ \t]*\"([^\"]*)\"" _ "${NECTAR_VERSIONS_JSON}")
        if(CMAKE_MATCH_1)
            set(NECTAR_RELEASE_VERSION "${CMAKE_MATCH_1}")
        endif()
    endif()
    set(NECTAR_GIT_COMMIT "unknown")
    find_package(Git QUIET)
    if(GIT_FOUND)
        execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --short HEAD
                        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
                        OUTPUT_VARIABLE _nectar_commit OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        if(_nectar_commit)
            set(NECTAR_GIT_COMMIT "${_nectar_commit}")
        endif()
    endif()
    set_source_files_properties(${PC_PORT_DIR}/pc_main.cpp PROPERTIES COMPILE_DEFINITIONS
        "NECTAR_RELEASE_VERSION=\"${NECTAR_RELEASE_VERSION}\";NECTAR_GIT_COMMIT=\"${NECTAR_GIT_COMMIT}\"")
    set(PC_PORT_SOURCES
        ${PC_PORT_DIR}/pc_main.cpp
        ${PC_PORT_DIR}/pc_gpu_preference.cpp
        ${PC_PORT_DIR}/pc_window.cpp
        ${PC_PORT_DIR}/pc_discord.cpp
        ${PC_PORT_DIR}/pc_gyro.cpp
        ${PC_PORT_DIR}/pc_xinput_usb.cpp
        ${PC_PORT_DIR}/pc_icon.cpp
        ${PC_PORT_DIR}/pc_file_dialog.cpp
        ${PC_PORT_DIR}/mods/pc_hd_model_convert.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../libs/nectar_assets/src/nhm.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../../libs/nectar_assets/src/charpack.cpp
        ${PC_PORT_DIR}/mods/pc_p2_pikmin_models.cpp
        ${PC_PORT_DIR}/pc_pad_axis.cpp
        ${PC_PORT_DIR}/pc_menu_pad.cpp
        ${PC_PORT_DIR}/pc_menu_pointer.cpp
        ${PC_PORT_DIR}/pc_menu_tap.cpp
        ${PC_PORT_DIR}/pc_menu_mode.cpp
        ${PC_PORT_DIR}/pc_text_box.cpp
        ${PC_PORT_DIR}/pc_menu_repeat.cpp
        ${PC_PORT_DIR}/pc_photo_mode.cpp
        ${PC_PORT_DIR}/settings/pc_settings.cpp
        ${PC_PORT_DIR}/settings/pc_settings_p2_shim.cpp
        ${PC_PORT_DIR}/settings/pc_p2_glass_assets.cpp
        ${PC_PORT_DIR}/pc_achievements.cpp
        ${PC_PORT_DIR}/pc_p2_cheats.cpp
        ${PC_PORT_DIR}/pc_record.cpp
        ${PC_PORT_DIR}/pc_p2_rules.cpp
        ${PC_PORT_DIR}/pc_p2_coop.cpp
        ${PC_PORT_DIR}/pc_p2_coop_movie_protagonist.cpp
        ${PC_PORT_DIR}/pc_p2_coop_movie_helpers.cpp
        ${PC_PORT_DIR}/pc_p2_captains.cpp
        ${PC_PORT_DIR}/pc_speedrun.cpp
        ${PC_PORT_DIR}/randomizer/pc_randomizer.cpp
        ${PC_PORT_DIR}/randomizer/pc_randomizer_catalog.cpp
        ${PC_PORT_DIR}/randomizer/pc_randomizer_audit.cpp
        ${PC_PORT_DIR}/randomizer/pc_randomizer_apply.cpp
        ${PC_PORT_DIR}/randomizer/pc_randomizer_cave.cpp
        ${PC_PORT_DIR}/randomizer/pc_randomizer_debug.cpp
        ${PC_PORT_DIR}/randomizer/pc_randomizer_enemies.cpp
        ${PC_PORT_DIR}/randomizer/pc_randomizer_logic.cpp
        ${PC_PORT_DIR}/pc_livesplit.cpp
        ${PC_PORT_DIR}/dolphin_stubs/p2_gx_stubs.cpp
        ${PC_PORT_DIR}/dolphin_stubs/p2_os_host.cpp
        ${PC_PORT_DIR}/dolphin_stubs/pc_dvd_open.cpp
        ${PC_PORT_DIR}/dolphin_stubs/pc_thp.cpp
        ${PC_PORT_DIR}/dolphin_stubs/card_stubs.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../pikmin1/pc_port/dolphin_stubs/pc_card_save_root.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/../pikmin1/pc_port/dolphin_stubs/pc_host_readable_os.cpp
        ${PC_PORT_DIR}/dolphin_stubs/p2_cpp_link.cpp
        ${PC_PORT_DIR}/audio/pc_aram.cpp
        ${PC_PORT_DIR}/audio/pc_dsp_host.cpp
        ${PC_PORT_DIR}/audio/pc_audio_drops.cpp
        ${PC_PORT_DIR}/audio/p2_audio_host.cpp
        $<$<BOOL:${PIKMIN_TOUCH}>:${PC_PORT_DIR}/touch/pc_touch.cpp>
        ${PC_PORT_DIR}/audio/jaudio_sink.cpp
        ${PC_PORT_DIR}/audio/pc_ast_stream.cpp
        ${PC_PORT_DIR}/gl/pc_gfx.cpp
        ${PC_PORT_DIR}/gl/pc_tev_shader.cpp
        ${PC_PORT_DIR}/gl/pc_postprocess.cpp
        ${PC_PORT_DIR}/gl/pc_texpack.cpp
        ${PC_PORT_DIR}/timing/pc_render_packet.cpp
        ${PC_PORT_DIR}/timing/pc_render_phase.cpp
        ${PC_PORT_DIR}/timing/pc_tick_profiler.cpp
    )

    if(ANDROID)
        list(APPEND PC_PORT_SOURCES
            ${PC_PORT_DIR}/android/pc_android.cpp
            ${PC_PORT_DIR}/android/pc_texpack_android.cpp
            ${PC_PORT_DIR}/android/pc_save_android.cpp)
    endif()

    find_package(Threads REQUIRED)
    if(NOT ANDROID)
        # Find SDL2 as Pikmin 1 does. Without it, the pkg-config fallback below
        # passes -lSDL2 with no library directory.
        find_package(SDL2 QUIET)
    endif()
    if(ANDROID)
        # Como Pikmin 1: android/app/jni/CMakeLists.txt añade SDL2 como target
        # antes de este árbol. El port incluye <SDL2/SDL.h>; un enlace en el
        # build reproduce esa disposición.
        if(NOT TARGET SDL2)
            message(FATAL_ERROR "Android: SDL2 must be added as a target before this project")
        endif()
        set(P2_SDL_LIBS SDL2)
        get_target_property(_sdl2_src SDL2 SOURCE_DIR)
        file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/sdl2-include")
        file(CREATE_LINK "${_sdl2_src}/include" "${CMAKE_CURRENT_BINARY_DIR}/sdl2-include/SDL2" SYMBOLIC)
        set(P2_SDL_INCLUDES "${CMAKE_CURRENT_BINARY_DIR}/sdl2-include" "${_sdl2_src}/include")
    elseif(TARGET SDL2::SDL2)
        set(P2_SDL_LIBS SDL2::SDL2)
        set(P2_SDL_INCLUDES "")
    elseif(SDL2_FOUND)
        set(P2_SDL_LIBS ${SDL2_LIBRARIES})
        set(P2_SDL_INCLUDES ${SDL2_INCLUDE_DIRS})
    else()
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(SDL2 REQUIRED sdl2)
        set(P2_SDL_LIBS ${SDL2_LIBRARIES})
        set(P2_SDL_INCLUDES ${SDL2_INCLUDE_DIRS})
    endif()

    # Paquetes de release (como Pikmin 1): SDL2 y el runtime de C/C++ dentro
    # del ejecutable, para que arranque en cualquier sistema sin DLL ni .so
    # propias. En Linux se compila así en el contenedor de release.
    if(WIN32)
        set(_p2_static_default ON)
    else()
        set(_p2_static_default OFF)
    endif()
    option(PIKMIN_STATIC_RUNTIME "Link SDL2 and the C/C++ runtime into the executable" ${_p2_static_default})
    if(PIKMIN_STATIC_RUNTIME AND NOT ANDROID)
        if(TARGET SDL2::SDL2-static)
            set(P2_SDL_LIBS SDL2::SDL2-static)
        elseif(WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/SDL2-mingw64/lib/libSDL2.a")
            # Sin config de CMake usable: la biblioteca estática y lo que pide.
            set(P2_SDL_LIBS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/SDL2-mingw64/lib/libSDL2.a"
                m dinput8 dxguid dxerr8 user32 gdi32 winmm imm32 ole32 oleaut32 shell32 setupapi version uuid)
        endif()
        if(WIN32)
            add_link_options(-static)
        elseif(NOT APPLE) # macOS: libc++ viene con el sistema; basta SDL2 estática
            # --exclude-libs: el libstdc++/SDL2 estáticos no se exportan (ver P1).
            # libgcc va dinámica: OSCancelThread usa pthread_cancel, que
            # desenrolla con el libgcc_s del sistema; con una copia estática
            # el personality de C++ usaba la otra y abortaba (issue #123, al
            # entrar en Story se cancela el hilo del e-Reader).
            add_link_options(-static-libstdc++ -Wl,--exclude-libs,ALL)
        endif()
    endif()
    if(P2_SDL_LIBS)
        list(FILTER P2_SDL_LIBS EXCLUDE REGEX "SDL2main")
    endif()
    # El paquete SDL2 de MinGW da include/SDL2 como ruta; el port incluye
    # <SDL2/SDL.h>, así que hace falta también la carpeta de arriba.
    if(WIN32 AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/third_party/SDL2-mingw64/include")
        list(APPEND P2_SDL_INCLUDES "${CMAKE_CURRENT_SOURCE_DIR}/third_party/SDL2-mingw64/include")
    endif()

    if(NOT ANDROID)
        find_package(OpenGL REQUIRED)
    endif()

    if(ANDROID)
        # Biblioteca que carga NectarActivity (SDL_main como entrada).
        add_library(${P2_GAME} SHARED ${PC_PORT_SOURCES})
        set_target_properties(${P2_GAME} PROPERTIES OUTPUT_NAME "${P2_OUTPUT_NAME}")
    else()
        add_executable(${P2_GAME} ${PC_PORT_SOURCES})
    endif()
    target_compile_options(${P2_GAME} PRIVATE ${NATIVE_COMPILE_OPTIONS} -Wno-unused-parameter)
    # GX-exact spot/distance light attenuation in the shader (see doLights).
    target_compile_definitions(${P2_GAME} PRIVATE PIKMIN2_GX_LIGHT_ATTN=1)
    if(NECTAR_ONLINE)
        if(NOT TARGET nectar_net)
            add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../libs/nectar_net" "${CMAKE_BINARY_DIR}/nectar_net")
        endif()
        target_link_libraries(${P2_GAME} PRIVATE nectar_net)
        target_compile_definitions(${P2_GAME} PRIVATE PIKI_NECTAR_ONLINE=1)
    else()
        target_compile_definitions(${P2_GAME} PRIVATE PIKI_NECTAR_ONLINE=0)
    endif()
    target_include_directories(${P2_GAME} PRIVATE
        ${PC_PORT_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${PC_PORT_DIR}/gl
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/xxhash
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/bcdec
        ${P2_SDL_INCLUDES}
    )
    if(ANDROID)
        target_link_libraries(${P2_GAME} PRIVATE ${P2_LEGACY} m ${P2_SDL_LIBS} GLESv3 EGL log android)
        # Android 15 exige bibliotecas alineadas a páginas de 16 KB en arm64.
        target_link_options(${P2_GAME} PRIVATE "-Wl,-z,max-page-size=16384")
    else()
        target_link_libraries(${P2_GAME} PRIVATE ${P2_LEGACY} m Threads::Threads ${P2_SDL_LIBS} OpenGL::GL)
        if(APPLE)
            # pc_mac_disable_press_and_hold calls the Objective-C runtime directly.
            target_link_libraries(${P2_GAME} PRIVATE "-framework Foundation")
        endif()
    endif()
    # Mandos Xbox 360 (XInput) por USB en macOS, que no trae driver para ellos:
    # se leen con libusb y se presentan a SDL como mando virtual (como en P1).
    option(PIKMIN_XINPUT_USB "Read USB Xbox 360-protocol controllers with libusb (macOS)" OFF)
    if(PIKMIN_XINPUT_USB)
        find_path(LIBUSB_INCLUDE_DIR libusb.h HINTS /opt/homebrew /usr/local PATH_SUFFIXES include/libusb-1.0 libusb-1.0)
        find_library(LIBUSB_LIBRARY NAMES usb-1.0 HINTS /opt/homebrew/lib /usr/local/lib)
        if(LIBUSB_INCLUDE_DIR AND LIBUSB_LIBRARY)
            target_include_directories(${P2_GAME} PRIVATE ${LIBUSB_INCLUDE_DIR})
            target_link_libraries(${P2_GAME} PRIVATE ${LIBUSB_LIBRARY})
            target_compile_definitions(${P2_GAME} PRIVATE PIKI_XINPUT_USB=1)
            message(STATUS "USB XInput controllers: libusb ${LIBUSB_LIBRARY}")
        else()
            message(WARNING "PIKMIN_XINPUT_USB=ON but libusb was not found (brew install libusb)")
        endif()
    endif()
    # Cliente TCP de LiveSplit (pc_livesplit.cpp), modo Speedrun.
    if(WIN32)
        target_link_libraries(${P2_GAME} PRIVATE ws2_32)
    endif()
    # -rdynamic + libdl: readable symbol names in the crash backtrace (pc_main.cpp).
    if(NOT WIN32)
        target_link_options(${P2_GAME} PRIVATE -rdynamic)
        target_link_libraries(${P2_GAME} PRIVATE ${CMAKE_DL_LIBS})
    endif()
    # pc_window.cpp usa Xlib en Linux de escritorio (como el port de Pikmin 1).
    if(UNIX AND NOT APPLE AND NOT ANDROID)
        target_link_libraries(${P2_GAME} PRIVATE X11)
    endif()

    # Source-only regression tests. Keep these as small executables so failures
    # identify the host subsystem involved and never require a window or game
    # assets. The JAudio integration check is routed through pikmin2_pc below;
    # it reports CTest's standard skip code until its native backend is wired.
    if(BUILD_TESTING AND NOT ANDROID)
        set(P2_HOST_TEST_TARGETS)
        if(APPLE AND PIKMIN_XINPUT_USB AND LIBUSB_INCLUDE_DIR)
            add_executable(p2_xinput_usb_test
                ../../tests/pc_xinput_usb_test.cpp pc_port/pc_xinput_usb.cpp)
            target_compile_definitions(p2_xinput_usb_test PRIVATE
                PIKI_XINPUT_USB=1 SDL_CreateThread=pc_xinput_test_create_thread)
            target_include_directories(p2_xinput_usb_test PRIVATE pc_port ${P2_SDL_INCLUDES} ${LIBUSB_INCLUDE_DIR})
            target_link_libraries(p2_xinput_usb_test PRIVATE ${P2_SDL_LIBS} Threads::Threads)
            add_test(NAME p2_xinput_usb_test COMMAND p2_xinput_usb_test)
        endif()
        function(pikmin2_add_host_test target)
            add_executable(${target} ${ARGN})
            target_compile_options(${target} PRIVATE ${NATIVE_COMPILE_OPTIONS} -Wno-unused-parameter)
            target_include_directories(${target} PRIVATE
                ${CMAKE_CURRENT_SOURCE_DIR}/include
                ${PC_PORT_DIR}
                ${PC_PORT_DIR}/audio
                ${PC_PORT_DIR}/gl
                ${PC_PORT_DIR}/save
                ${PC_PORT_DIR}/timing
                ${P2_SDL_INCLUDES}
            )
            target_link_libraries(${target} PRIVATE Threads::Threads ${P2_SDL_LIBS})
            add_test(NAME ${target} COMMAND ${target})
            set_tests_properties(${target} PROPERTIES
                WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
            )
            set(P2_HOST_TEST_TARGETS ${P2_HOST_TEST_TARGETS} ${target} PARENT_SCOPE)
        endfunction()

        # Android merged-gamepad names versus desktop motion nodes (issue #213)
        pikmin2_add_host_test(p2_pad_filter_test
            ${PC_PORT_DIR}/pc_pad_filter_test.cpp
        )
        # Readable host memory for the GX bounds (issue #45: macOS has no /proc)
        pikmin2_add_host_test(p2_host_readable_test
            ${CMAKE_CURRENT_SOURCE_DIR}/../pikmin1/pc_port/dolphin_stubs/pc_host_readable_test.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../pikmin1/pc_port/dolphin_stubs/pc_host_readable_os.cpp
        )
        # Card calls against a save folder the system refuses to examine. Same
        # test source as Pikmin 1 (../../tests).
        pikmin2_add_host_test(p2_card_folder_error_test
            ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/pc_card_folder_error_test.cpp
            ${PC_PORT_DIR}/dolphin_stubs/card_stubs.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../pikmin1/pc_port/dolphin_stubs/pc_card_save_root.cpp
        )

        # Archives that are missing, damaged or held by another program: the
        # real JKRArchive::mount over a few small files.
        set(P2_JKERNEL_DIR ${PIKMIN2_DECOMP_DIR}/src/JSystem/JKernel)
        add_library(p2_dvd_open_jkr OBJECT
            ${P2_JKERNEL_DIR}/JKRArchivePri.cpp
            ${P2_JKERNEL_DIR}/JKRArchivePub.cpp
            ${P2_JKERNEL_DIR}/JKRDisposer.cpp
            ${P2_JKERNEL_DIR}/JKRDvdFile.cpp
            ${P2_JKERNEL_DIR}/JKRDvdRipper.cpp
            ${P2_JKERNEL_DIR}/JKRExpHeap.cpp
            ${P2_JKERNEL_DIR}/JKRFile.cpp
            ${P2_JKERNEL_DIR}/JKRFileLoader.cpp
            ${P2_JKERNEL_DIR}/JKRHeap.cpp
            ${P2_JKERNEL_DIR}/JKRMemArchive.cpp
            ${PIKMIN2_DECOMP_DIR}/src/JSystem/JSupport/JSUList.cpp
        )
        target_compile_options(p2_dvd_open_jkr PRIVATE ${LEGACY_COMPILE_OPTIONS})
        target_include_directories(p2_dvd_open_jkr PRIVATE ${PC_PORT_DIR})
        pikmin2_add_host_test(p2_dvd_open_test
            ${PC_PORT_DIR}/dolphin_stubs/pc_dvd_open_test.cpp
            ${PC_PORT_DIR}/dolphin_stubs/pc_dvd_open.cpp
            $<TARGET_OBJECTS:p2_dvd_open_jkr>
        )
        target_link_libraries(p2_dvd_open_test PRIVATE ${CMAKE_DL_LIBS})
        # It writes its files into the current directory.
        set_tests_properties(p2_dvd_open_test PROPERTIES
            WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" TIMEOUT 30)
        # Touch control layer: simulated fingers in, PAD_* buttons and stick
        # out. Same test source as Pikmin 1 (../../tests); renderer, window and
        # settings are stubbed, so it needs no GPU, window or art. The layer is
        # only built with -DPIKMIN_TOUCH=ON, so the test is too.
        if(PIKMIN_TOUCH)
            pikmin2_add_host_test(p2_touch_test
                ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/pc_touch_test.cpp
                ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/pc_touch_test_stubs.cpp
                ${PC_PORT_DIR}/touch/pc_touch.cpp
            )
            target_include_directories(p2_touch_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../tests
                ${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb)
            # The layer reads pikmin_touch_layout.conf from the current
            # directory; a scratch one keeps a player's saved layout out.
            set_tests_properties(p2_touch_test PROPERTIES
                WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
        endif()
        pikmin2_add_host_test(p2_randomizer_test
            ${PC_PORT_DIR}/randomizer/pc_randomizer_test.cpp
            ${PC_PORT_DIR}/randomizer/pc_randomizer.cpp
            ${PC_PORT_DIR}/randomizer/pc_randomizer_catalog.cpp
            ${PC_PORT_DIR}/randomizer/pc_randomizer_enemies.cpp
            ${PC_PORT_DIR}/randomizer/pc_randomizer_logic.cpp
            ${PC_PORT_DIR}/randomizer/pc_randomizer_cave.cpp
        )
        pikmin2_add_host_test(p2_aram_test
            ${PC_PORT_DIR}/audio/pc_aram_test.cpp
            ${PC_PORT_DIR}/audio/pc_aram.cpp
        )
        pikmin2_add_host_test(p2_dsp_host_test
            ${PC_PORT_DIR}/audio/pc_dsp_host_test.cpp
            ${PC_PORT_DIR}/audio/pc_dsp_host.cpp
            ${PC_PORT_DIR}/audio/pc_aram.cpp
            ${PC_PORT_DIR}/audio/pc_audio_drops.cpp
        )
        pikmin2_add_host_test(p2_envelope_test
            ${PC_PORT_DIR}/audio/pc_envelope_test.cpp
            ${PC_PORT_DIR}/audio/pc_envelope.cpp
        )
        # Movies that are missing or damaged must end. Fake clock, no audio
        # device, nothing drawn.
        pikmin2_add_host_test(p2_thp_test
            ${PC_PORT_DIR}/dolphin_stubs/pc_thp_test.cpp
            ${PC_PORT_DIR}/dolphin_stubs/pc_thp.cpp
        )
        target_compile_definitions(p2_thp_test PRIVATE SDL_GetTicks=pc_thp_test_ticks)
        target_include_directories(p2_thp_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb)
        pikmin2_add_host_test(p2_postprocess_test
            ${PC_PORT_DIR}/gl/pc_postprocess_test.cpp
            ${PC_PORT_DIR}/gl/pc_postprocess.cpp
        )
        pikmin2_add_host_test(p2_captain_preview_layout_test
            ${PC_PORT_DIR}/pc_p2_captain_preview_layout_test.cpp
        )
        pikmin2_add_host_test(p2_zukan_rows_test
            ${PC_PORT_DIR}/pc_p2_zukan_rows_test.cpp
        )
        # Ranuras de los personajes del creador de modelos (Load/Characters).
        pikmin2_add_host_test(p2_custom_characters_test
            ${PC_PORT_DIR}/pc_p2_custom_characters_test.cpp
            ${PC_PORT_DIR}/pc_p2_captains.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../libs/nectar_assets/src/charpack.cpp
        )
        target_include_directories(p2_custom_characters_test PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/../../libs/nectar_assets/include
            ${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb)
        pikmin2_add_host_test(p2_tev_shader_test
            ${PC_PORT_DIR}/gl/pc_tev_shader_test.cpp
            ${PC_PORT_DIR}/gl/pc_tev_shader.cpp
        )
        pikmin2_add_host_test(p2_mesh_arena_test
            ${PC_PORT_DIR}/gl/pc_mesh_arena_test.cpp
        )

        # The same lighting the game compiles, not the fallback branch of the header.
        target_compile_definitions(p2_tev_shader_test PRIVATE PIKMIN2_GX_LIGHT_ATTN=1)
        pikmin2_add_host_test(p2_gx_vertex_decode_test
            ${PC_PORT_DIR}/gl/pc_gx_vertex_decode_test.cpp
        )
        # How the finished frame reaches the window (same test as Pikmin 1)
        pikmin2_add_host_test(p2_present_path_test
            ${CMAKE_CURRENT_SOURCE_DIR}/../pikmin1/pc_port/gl/pc_present_path_test.cpp
        )

        pikmin2_add_host_test(p2_gx_texgen_test
            ${PC_PORT_DIR}/gl/pc_gx_texgen_test.cpp
        )

        pikmin2_add_host_test(p2_texture_filter_test
            ${PC_PORT_DIR}/gl/pc_gfx_texture_filter_test.cpp
        )
        pikmin2_add_host_test(p2_mtx_interp_test
            ${PC_PORT_DIR}/timing/pc_mtx_interp_test.cpp
        )
        pikmin2_add_host_test(p2_menu_repeat_test
            ${PC_PORT_DIR}/pc_menu_repeat_test.cpp
            ${PC_PORT_DIR}/pc_menu_repeat.cpp
        )
        pikmin2_add_host_test(p2_pad_axis_test
            ${PC_PORT_DIR}/pc_pad_axis_test.cpp
            ${PC_PORT_DIR}/pc_pad_axis.cpp
        )
        pikmin2_add_host_test(p2_menu_pad_test
            ${PC_PORT_DIR}/pc_menu_pad_test.cpp
            ${PC_PORT_DIR}/pc_menu_pad.cpp
        )
        pikmin2_add_host_test(p2_menu_pointer_test
            ${PC_PORT_DIR}/pc_menu_pointer_test.cpp
            ${PC_PORT_DIR}/pc_menu_pointer.cpp
        )
        pikmin2_add_host_test(p2_shore_probe_test
            ${PC_PORT_DIR}/pc_shore_probe_test.cpp
        )
        pikmin2_add_host_test(p2_pause_key_test
            ${PC_PORT_DIR}/pc_pause_key_test.cpp
        )
        pikmin2_add_host_test(p2_dpad_keys_test
            ${PC_PORT_DIR}/pc_dpad_keys_test.cpp
        )
        pikmin2_add_host_test(p2_text_box_test
            ${PC_PORT_DIR}/pc_text_box_test.cpp
        )
        pikmin2_add_host_test(p2_mac_keys_test
            ${PC_PORT_DIR}/pc_mac_keys_test.cpp
        )
        if(APPLE)
            target_link_libraries(p2_mac_keys_test PRIVATE "-framework Foundation")
        endif()
        pikmin2_add_host_test(p2_coop_movie_protagonist_test
            ${PC_PORT_DIR}/pc_p2_coop_movie_protagonist_test.cpp
            ${PC_PORT_DIR}/pc_p2_coop_movie_protagonist.cpp
        )
        pikmin2_add_host_test(p2_exit_after_test
            ${PC_PORT_DIR}/pc_exit_after_test.cpp
        )
        pikmin2_add_host_test(p2_photo_mode_test
            ${PC_PORT_DIR}/pc_photo_mode_test.cpp
            ${PC_PORT_DIR}/pc_photo_mode.cpp
        )
        pikmin2_add_host_test(p2_generator_cache_validation_test
            ${PC_PORT_DIR}/save/pc_generator_cache_validation_test.cpp
        )
        pikmin2_add_host_test(p2_camera_snapshot_test
            ${PC_PORT_DIR}/timing/pc_camera_snapshot_test.cpp
            ${PC_PORT_DIR}/timing/pc_camera_snapshot.cpp
        )
        pikmin2_add_host_test(p2_frame_scheduler_test
            ${PC_PORT_DIR}/timing/pc_frame_scheduler_test.cpp
            ${PC_PORT_DIR}/timing/pc_frame_scheduler.cpp
        )
        pikmin2_add_host_test(p2_render_packet_test
            ${PC_PORT_DIR}/timing/pc_render_packet_test.cpp
            ${PC_PORT_DIR}/timing/pc_render_packet.cpp
        )
        pikmin2_add_host_test(p2_render_phase_test
            ${PC_PORT_DIR}/timing/pc_render_phase_test.cpp
            ${PC_PORT_DIR}/timing/pc_render_phase.cpp
        )
        pikmin2_add_host_test(p2_tick_profiler_test
            ${PC_PORT_DIR}/timing/pc_tick_profiler_test.cpp
            ${PC_PORT_DIR}/timing/pc_tick_profiler.cpp
        )
        pikmin2_add_host_test(p2_visual_snapshot_test
            ${PC_PORT_DIR}/timing/pc_visual_snapshot_test.cpp
            ${PC_PORT_DIR}/timing/pc_visual_snapshot.cpp
        )
        pikmin2_add_host_test(p2_visual_runtime_test
            ${PC_PORT_DIR}/timing/pc_visual_runtime_test.cpp
            ${PC_PORT_DIR}/timing/pc_visual_runtime.cpp
            ${PC_PORT_DIR}/timing/pc_visual_snapshot.cpp
            ${PC_PORT_DIR}/timing/pc_render_phase.cpp
        )

        # The real JKRHeap/JKRExpHeap (and their global operator new/delete), for
        # tests that make a section heap current around the code they check.
        add_library(p2_test_jkr_heap OBJECT
            ${PIKMIN2_DECOMP_DIR}/src/JSystem/JKernel/JKRHeap.cpp
            ${PIKMIN2_DECOMP_DIR}/src/JSystem/JKernel/JKRExpHeap.cpp
            ${PIKMIN2_DECOMP_DIR}/src/JSystem/JKernel/JKRDisposer.cpp
            ${PIKMIN2_DECOMP_DIR}/src/JSystem/JSupport/JSUList.cpp
        )
        target_compile_options(p2_test_jkr_heap PRIVATE ${LEGACY_COMPILE_OPTIONS})
        target_include_directories(p2_test_jkr_heap PRIVATE ${PC_PORT_DIR})

        # Custom character data vs section heaps.
        pikmin2_add_host_test(p2_custom_character_heap_test
            ${PC_PORT_DIR}/pc_p2_custom_character_heap_test.cpp
            ${PC_PORT_DIR}/pc_p2_captains.cpp
            ${PC_PORT_DIR}/mods/pc_p2_pikmin_models.cpp
            ${PIKMIN2_DECOMP_DIR}/src/plugProjectKandoU/pcCustomCharacter.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../libs/nectar_assets/src/charpack.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/../../libs/nectar_assets/src/nhm.cpp
            $<TARGET_OBJECTS:p2_test_jkr_heap>
        )
        target_link_libraries(p2_custom_character_heap_test PRIVATE ${CMAKE_DL_LIBS})

        # Touch layer lists vs section heaps (issue #238).
        if(PIKMIN_TOUCH)
            pikmin2_add_host_test(p2_touch_heap_test
                ${PC_PORT_DIR}/touch/pc_touch_heap_test.cpp
                ${PC_PORT_DIR}/touch/pc_touch.cpp
                $<TARGET_OBJECTS:p2_test_jkr_heap>
            )
            target_include_directories(p2_touch_heap_test PRIVATE
                ${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb
            )
            # JKRHeap.cpp's heap log names callers with dladdr.
            target_link_libraries(p2_touch_heap_test PRIVATE ${CMAKE_DL_LIBS})
            # JKRExpHeap::do_free's own check (PIKMIN_HEAP_CHECK_FREE) reports a
            # free of a block the heap never handed out instead of corrupting it.
            set_tests_properties(p2_touch_heap_test PROPERTIES
                ENVIRONMENT "PIKMIN_HEAP_CHECK_FREE=1"
                FAIL_REGULAR_EXPRESSION "not in used list"
                TIMEOUT 30
            )
        endif()

        # The Health & Safety screen only exists on the USA disc, so its skip
        # option (and this check) only ship in that build. string(JSON) needs 3.19.
        if(PIKMIN_GAME_VERSION STREQUAL "VERSION_GPVE01" AND CMAKE_VERSION VERSION_GREATER_EQUAL 3.19)
            add_test(NAME p2_skip_health_safety_setting_test
                COMMAND ${CMAKE_COMMAND}
                    -DP2_GAME=$<TARGET_FILE:${P2_GAME}>
                    -DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/p2_skip_health_safety_setting_test
                    -P ${PC_PORT_DIR}/settings/pc_settings_skip_health_safety_test.cmake)
            set_tests_properties(p2_skip_health_safety_setting_test PROPERTIES TIMEOUT 60)
        endif()
    endif()
    message(STATUS "Port layer: ENABLED (Fase 4 — GX fifo → pc_gfx / OpenGL)")
else()
    message(STATUS "Port layer: DISABLED (origa PIKMIN2_ENABLE_PORT_LAYER=ON)")
endif()

###############################################################################
#  PIKMIN2_ASAN — diagnostic build
#
#  The GC code relies on JKR heaps, which tolerate patterns glibc's malloc does
#  not (double delete, destructor run twice, free of a stale pointer). Those
#  corrupt the heap silently and surface hundreds of frames later somewhere
#  unrelated. ASan aborts at the offending free instead, with both stacks.
#
#    cmake -S . -B build-asan -DPIKMIN2_ASAN=ON && cmake --build build-asan -j
#    ASAN_OPTIONS=detect_leaks=0:abort_on_error=1 ./build-asan/pikmin2_pc
#
#  Roughly 2x slower: a debugging build, not one to play on.
###############################################################################
if(PIKMIN2_ASAN)
    set(P2_ASAN_FLAGS -fsanitize=address -fno-omit-frame-pointer -g)
    foreach(tgt ${P2_LEGACY} ${P2_GAME} ${P2_HOST_TEST_TARGETS})
        if(TARGET ${tgt})
            target_compile_options(${tgt} PRIVATE ${P2_ASAN_FLAGS})
            target_link_options(${tgt} PRIVATE -fsanitize=address)
        endif()
    endforeach()
    message(STATUS "AddressSanitizer: ENABLED (diagnostic build, ~2x slower)")
endif()

###############################################################################
#  PIKMIN2_TSAN — race detector for main / JASAudioThread / DVD threads
#
#    cmake -S . -B build-tsan -DPIKMIN2_TSAN=ON && cmake --build build-tsan -j
#    TSAN_OPTIONS=halt_on_error=0:second_deadlock_stack=1 ./build-tsan/pikmin2_pc
#
#  Cannot be combined with PIKMIN2_ASAN. Expect reports on GX/ARAM buffers the
#  GameCube also shared without locks (DMA semantics); triage by call stack.
###############################################################################
if(PIKMIN2_TSAN)
    if(PIKMIN2_ASAN)
        message(FATAL_ERROR "PIKMIN2_TSAN and PIKMIN2_ASAN are mutually exclusive")
    endif()
    set(P2_TSAN_FLAGS -fsanitize=thread -fno-omit-frame-pointer -g)
    foreach(tgt ${P2_LEGACY} ${P2_GAME} ${P2_HOST_TEST_TARGETS})
        if(TARGET ${tgt})
            target_compile_options(${tgt} PRIVATE ${P2_TSAN_FLAGS})
            target_link_options(${tgt} PRIVATE -fsanitize=thread)
        endif()
    endforeach()
    message(STATUS "ThreadSanitizer: ENABLED (diagnostic build)")
endif()

# Personajes del creador de modelos (Load/Characters): charpack lee su
# character.json y comprueba el retrato, como en Pikmin 1.
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/../../libs/nectar_assets/src/charpack.cpp PROPERTIES
    INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/../pikmin1/third_party/nlohmann/include;${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb")
