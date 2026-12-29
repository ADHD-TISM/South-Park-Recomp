cmake_minimum_required(VERSION 3.20)

project(SouthParkRecompiled LANGUAGES C CXX)
set(CMAKE_C_STANDARD 17)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if (CMAKE_VERSION VERSION_GREATER_EQUAL "3.24.0")
    cmake_policy(SET CMP0135 NEW)
endif()

# Opt out of constexpr mutex constructor on windows to prevent vcredist issues
if (WIN32)
    add_compile_definitions(_DISABLE_CONSTEXPR_MUTEX_CONSTRUCTOR NOMINMAX _CRT_SECURE_NO_WARNINGS)
endif()

# Keep the build folder path out of the program: __FILE__ strings start at "." instead.
if (NOT WIN32)
    # The game's code and RT64 read memory as other types and count on wrapping sums: clang-cl
    # allows that, gcc and clang on Linux only when told.
    add_compile_options("-fmacro-prefix-map=${CMAKE_SOURCE_DIR}=." -fno-strict-aliasing -fwrapv)
elseif (CMAKE_C_COMPILER_ID STREQUAL "Clang")
    add_compile_options("/clang:-fmacro-prefix-map=${CMAKE_SOURCE_DIR}=.")
endif()

set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

# SDL 2.26 (bundled with RT64) redefines _m_prefetch, which newer clang has as a builtin.
# Defining the header guard skips that block.
if (CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    add_compile_definitions(__PRFCHWINTRIN_H)
endif()

# Which release this build tree makes: us (build/) or br (build-br/, tools: build.bat br).
set(SP_REGION "us" CACHE STRING "Game release: us or br")
if (SP_REGION STREQUAL "br")
    set(SP_PROGRAM SouthParkBrazilRecompiled)
    set(SP_FUNCS_DIR ${CMAKE_SOURCE_DIR}/RecompiledFuncs.br)
    set(SP_RSP_DIR ${CMAKE_SOURCE_DIR}/rsp.br)
elseif (SP_REGION STREQUAL "us")
    set(SP_PROGRAM SouthParkRecompiled)
    set(SP_FUNCS_DIR ${CMAKE_SOURCE_DIR}/RecompiledFuncs)
    set(SP_RSP_DIR ${CMAKE_SOURCE_DIR}/rsp)
else()
    message(FATAL_ERROR "SP_REGION must be us or br")
endif()

if (NOT WIN32)
    set(NFD_PORTAL ON CACHE BOOL "" FORCE)   # RT64's file dialog without GTK
endif()
set(RT64_STATIC TRUE)
set(RT64_SDL_WINDOW_VULKAN TRUE)
add_compile_definitions(HLSL_CPU)

add_subdirectory(${CMAKE_SOURCE_DIR}/lib/rt64 ${CMAKE_BINARY_DIR}/rt64)
# RT64 builds with warnings as errors; clang 22 has warnings its pinned sources predate.
target_compile_options(rt64 PRIVATE -Wno-error)
add_subdirectory(${CMAKE_SOURCE_DIR}/lib/N64ModernRuntime)

# ---- recompiled game code -------------------------------------------------
file(GLOB RECOMPILED_FUNCS CONFIGURE_DEPENDS ${SP_FUNCS_DIR}/*.c)
add_library(RecompiledFuncs STATIC ${RECOMPILED_FUNCS})
target_include_directories(RecompiledFuncs PRIVATE
    ${CMAKE_SOURCE_DIR}/lib/N64ModernRuntime/N64Recomp/include
    ${CMAKE_SOURCE_DIR}/lib/N64ModernRuntime/ultramodern/include
    ${CMAKE_SOURCE_DIR}/lib/N64ModernRuntime/librecomp/include
    ${CMAKE_SOURCE_DIR}/src)
if (MSVC)
    # Recompiled code is machine written: no warnings, favour compile speed.
    target_compile_options(RecompiledFuncs PRIVATE /W0 /Ob0)
elseif (NOT WIN32)
    target_compile_options(RecompiledFuncs PRIVATE -w)
    if (CMAKE_C_COMPILER_ID STREQUAL "GNU")
        # recomp.h gives each game function optimize("rounding-math"), and with that attribute gcc drops
        # -fno-strict-aliasing for the function: the option for the whole file instead, the attribute empty.
        target_compile_options(RecompiledFuncs PRIVATE -frounding-math "-Doptimize(x)=")
    endif()
endif()

# ---- game executable ------------------------------------------------------
file(GLOB GAME_SOURCES ${CMAKE_SOURCE_DIR}/src/*.cpp ${CMAKE_SOURCE_DIR}/src/*.c)
add_executable(${SP_PROGRAM} ${GAME_SOURCES} ${SP_FUNCS_DIR}/lookup.cpp)
if (WIN32)
    set(CMAKE_NINJA_CMCLDEPS_RC OFF)   # cmcldeps ran rc.exe with arguments it refuses (RC1107)
    enable_language(RC)
    # Version information (Properties > Details), in its own target: rc.exe fails on the program's include list.
    add_library(sp_version OBJECT src/sp_version.rc)
    if (SP_REGION STREQUAL "br")
        target_compile_definitions(sp_version PRIVATE SP_REGION_BR)
    endif()
    target_sources(${SP_PROGRAM} PRIVATE $<TARGET_OBJECTS:sp_version>)
endif()
# The RSP vector unit helpers in librecomp use SSSE3 and SSE4.1 intrinsics.
target_compile_options(${SP_PROGRAM} PRIVATE -mssse3 -msse4.1)
if (SP_REGION STREQUAL "br")
    target_compile_definitions(${SP_PROGRAM} PRIVATE SP_REGION_BR)
endif()
# Test builds only (sp_modern.cpp: SP_WARP, SP_TRACE_AIM; sp_os.cpp: SP_TRACE_STEP;
# sp_audio.cpp: SP_AUDIO_COMPARE): cmake -DSP_TEST_AIDS=ON build.
# tools/release.py refuses a program that has them.
option(SP_TEST_AIDS "Test switches that move the player or trace the aim" OFF)
if (SP_TEST_AIDS)
    set_source_files_properties(${CMAKE_SOURCE_DIR}/src/sp_modern.cpp ${CMAKE_SOURCE_DIR}/src/sp_os.cpp
        ${CMAKE_SOURCE_DIR}/src/sp_audio.cpp PROPERTIES COMPILE_DEFINITIONS SP_TEST_AIDS)
    target_sources(${SP_PROGRAM} PRIVATE ${SP_RSP_DIR}/aspMain.cpp)   # sp_audio.cpp compares its mixer with it
endif()

# Settings test, without the game: build.bat control_style_test, then build/control_style_test.exe.
# The source zip has no tests folder.
if (EXISTS ${CMAKE_SOURCE_DIR}/tests/control_style_test.cpp)
    add_executable(control_style_test EXCLUDE_FROM_ALL tests/control_style_test.cpp src/sp_settings.cpp)
    target_include_directories(control_style_test PRIVATE src)
endif()
if (EXISTS ${CMAKE_SOURCE_DIR}/tests/n64_pad_test.cpp)
    add_executable(n64_pad_test EXCLUDE_FROM_ALL tests/n64_pad_test.cpp)
    target_include_directories(n64_pad_test PRIVATE src)
endif()
# The sound mixer against the recompiled microcode: build.bat audio_mixer_test, then build/audio_mixer_test.exe <ROM>.
if (EXISTS ${CMAKE_SOURCE_DIR}/tests/audio_mixer_test.cpp AND EXISTS ${SP_RSP_DIR}/aspMain.cpp)
    add_executable(audio_mixer_test EXCLUDE_FROM_ALL tests/audio_mixer_test.cpp src/sp_audio.cpp ${SP_RSP_DIR}/aspMain.cpp)
    target_include_directories(audio_mixer_test PRIVATE src ${CMAKE_SOURCE_DIR}/lib/N64ModernRuntime/N64Recomp/include
        ${CMAKE_SOURCE_DIR}/lib/N64ModernRuntime/ultramodern/include ${CMAKE_SOURCE_DIR}/lib/N64ModernRuntime/librecomp/include
        ${CMAKE_SOURCE_DIR}/lib/N64ModernRuntime/thirdparty/concurrentqueue)
    target_compile_options(audio_mixer_test PRIVATE -mssse3 -msse4.1)
endif()

set(SDL2_DIR_WIN ${CMAKE_SOURCE_DIR}/lib/rt64/src/contrib/mupen64plus-win32-deps/SDL2-2.26.3)

target_include_directories(${SP_PROGRAM} PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${SP_FUNCS_DIR}
    ${CMAKE_SOURCE_DIR}/lib/N64ModernRuntime/N64Recomp/include
    ${CMAKE_SOURCE_DIR}/lib/N64ModernRuntime/thirdparty/concurrentqueue
    ${CMAKE_SOURCE_DIR}/lib/rt64/src
    ${CMAKE_SOURCE_DIR}/lib/rt64/src/contrib
    ${CMAKE_SOURCE_DIR}/lib/rt64/src/contrib/hlslpp/include
    ${CMAKE_SOURCE_DIR}/lib/rt64/src/contrib/dxc/inc
    ${CMAKE_SOURCE_DIR}/lib/rt64/src/rhi
    ${CMAKE_SOURCE_DIR}/lib/rt64/src/render
    ${CMAKE_SOURCE_DIR}/lib/rt64/src/contrib/nativefiledialog-extended/src/include
    ${CMAKE_BINARY_DIR}/rt64/src
    ${CMAKE_BINARY_DIR}/src)   # shaders/*.hlsl.*.h, made with rt64 (sp_overlay.cpp)

if (WIN32)
target_include_directories(${SP_PROGRAM} PRIVATE ${SDL2_DIR_WIN}/include)
target_link_directories(${SP_PROGRAM} PRIVATE ${SDL2_DIR_WIN}/lib/x64)
# mincore.lib: VirtualAlloc2, MapViewOfFile3, UnmapViewOfFile2 (TLB views of RDRAM).
target_link_libraries(${SP_PROGRAM} PRIVATE RecompiledFuncs librecomp ultramodern rt64 SDL2 SDL2main Winmm.lib mincore.lib DbgHelp.lib)
else()
    find_package(SDL2 REQUIRED)
    find_package(Threads REQUIRED)
    target_include_directories(${SP_PROGRAM} PRIVATE ${SDL2_INCLUDE_DIRS})
    # As RT64 itself is built (its CMakeLists.txt): the window is an SDL_Window.
    target_compile_definitions(${SP_PROGRAM} PRIVATE RT64_SDL_WINDOW_VULKAN)
    target_link_libraries(${SP_PROGRAM} PRIVATE RecompiledFuncs librecomp ultramodern rt64 ${SDL2_LIBRARIES} Threads::Threads ${CMAKE_DL_LIBS})
    set_source_files_properties(${CMAKE_SOURCE_DIR}/src/sp_menu.cpp PROPERTIES COMPILE_DEFINITIONS
        "SP_MENU_FONT=\"${CMAKE_SOURCE_DIR}/lib/rt64/src/contrib/imgui/misc/fonts/Roboto-Medium.ttf\"")
endif()

if (WIN32)
    # The DXC DLL pair the release ships: v1.10.2611, put in lib/dxc by tools/fetch_dxc.py.
    # Without it, RT64's own v1.7.2212 pair (its dxil.dll may not be redistributed; release.py
    # refuses it). The two DLLs must come from one release: a new dxil.dll with the old
    # dxcompiler.dll hangs at start. Checked at configure time: run cmake again after fetch_dxc.
    # The SHA-256 sums of tools/fetch_dxc.py: a mixed or damaged pair is never used.
    set(SP_DXC_DIR "${CMAKE_SOURCE_DIR}/lib/dxc")
    if (EXISTS "${SP_DXC_DIR}/dxil.dll" AND EXISTS "${SP_DXC_DIR}/dxcompiler.dll")
        file(SHA256 "${SP_DXC_DIR}/dxil.dll" SP_DXIL_SUM)
        file(SHA256 "${SP_DXC_DIR}/dxcompiler.dll" SP_DXCOMPILER_SUM)
        # A changed DLL here runs cmake again, so the sums are checked again.
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${SP_DXC_DIR}/dxil.dll" "${SP_DXC_DIR}/dxcompiler.dll")
    endif()
    if (NOT SP_DXIL_SUM STREQUAL "5f85c590a2580c261c8969d1667b8ffeb9bd4bb4e983e067ec880ae4e7039b85" OR
            NOT SP_DXCOMPILER_SUM STREQUAL "518cca724267f5d89e1ab5610b70cdcb29311ed65bb9f20ce956f451e7245238")
        set(SP_DXC_DIR "${CMAKE_SOURCE_DIR}/lib/rt64/src/contrib/dxc/bin/x64")
        message(WARNING "lib/dxc lacks the DXC v1.10.2611 dxil.dll and dxcompiler.dll: RT64's DXC v1.7.2212 DLLs are used (run python tools/fetch_dxc.py, then cmake again)")
    endif()
    add_custom_command(TARGET ${SP_PROGRAM} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${SDL2_DIR_WIN}/lib/x64/SDL2.dll"
            $<TARGET_FILE_DIR:${SP_PROGRAM}>)
    # Its own rule, not a post-link step: a repaired or missing DLL is copied without a relink.
    # The program lands in CMAKE_BINARY_DIR (CMAKE_RUNTIME_OUTPUT_DIRECTORY above).
    add_custom_command(OUTPUT "${CMAKE_BINARY_DIR}/dxil.dll" "${CMAKE_BINARY_DIR}/dxcompiler.dll"
        COMMAND ${CMAKE_COMMAND} -E copy "${SP_DXC_DIR}/dxil.dll" "${SP_DXC_DIR}/dxcompiler.dll" "${CMAKE_BINARY_DIR}"
        DEPENDS "${SP_DXC_DIR}/dxil.dll" "${SP_DXC_DIR}/dxcompiler.dll")
    add_custom_target(sp_dxc_dlls ALL DEPENDS "${CMAKE_BINARY_DIR}/dxil.dll" "${CMAKE_BINARY_DIR}/dxcompiler.dll")
    add_dependencies(${SP_PROGRAM} sp_dxc_dlls)
endif()

# No console window. main() stays the entry point (SDL_MAIN_HANDLED). Output still reaches
# a redirect or pipe; without one the game writes <data>/logs/southpark.log.
if (WIN32)
    target_link_options(${SP_PROGRAM} PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup /PDBALTPATH:${SP_PROGRAM}.pdb)
endif()
