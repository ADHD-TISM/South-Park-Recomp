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
if (CMAKE_C_COMPILER_ID STREQUAL "Clang")
    add_compile_options("/clang:-fmacro-prefix-map=${CMAKE_SOURCE_DIR}=.")
endif()

set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

# SDL 2.26 (bundled with RT64) redefines _m_prefetch, which newer clang has as a builtin.
# Defining the header guard skips that block.
if (CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    add_compile_definitions(__PRFCHWINTRIN_H)
endif()

set(RT64_STATIC TRUE)
set(RT64_SDL_WINDOW_VULKAN TRUE)
add_compile_definitions(HLSL_CPU)

add_subdirectory(${CMAKE_SOURCE_DIR}/lib/rt64 ${CMAKE_BINARY_DIR}/rt64)
# RT64 builds with warnings as errors; clang 22 has warnings its pinned sources predate.
target_compile_options(rt64 PRIVATE -Wno-error)
add_subdirectory(${CMAKE_SOURCE_DIR}/lib/N64ModernRuntime)

# ---- recompiled game code -------------------------------------------------
file(GLOB RECOMPILED_FUNCS CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/RecompiledFuncs/*.c)
add_library(RecompiledFuncs STATIC ${RECOMPILED_FUNCS})
target_include_directories(RecompiledFuncs PRIVATE
    ${CMAKE_SOURCE_DIR}/lib/N64ModernRuntime/N64Recomp/include
    ${CMAKE_SOURCE_DIR}/lib/N64ModernRuntime/ultramodern/include
    ${CMAKE_SOURCE_DIR}/lib/N64ModernRuntime/librecomp/include
    ${CMAKE_SOURCE_DIR}/src)
if (MSVC)
    # Recompiled code is machine written: no warnings, favour compile speed.
    target_compile_options(RecompiledFuncs PRIVATE /W0 /Ob0)
endif()

# ---- game executable ------------------------------------------------------
file(GLOB GAME_SOURCES ${CMAKE_SOURCE_DIR}/src/*.cpp ${CMAKE_SOURCE_DIR}/src/*.c)
add_executable(SouthParkRecompiled ${GAME_SOURCES} ${CMAKE_SOURCE_DIR}/RecompiledFuncs/lookup.cpp)
if (EXISTS ${CMAKE_SOURCE_DIR}/rsp/aspMain.cpp)
    target_sources(SouthParkRecompiled PRIVATE ${CMAKE_SOURCE_DIR}/rsp/aspMain.cpp)
endif()

# The RSP vector unit helpers in librecomp use SSSE3 and SSE4.1 intrinsics.
target_compile_options(SouthParkRecompiled PRIVATE -mssse3 -msse4.1)

set(SDL2_DIR_WIN ${CMAKE_SOURCE_DIR}/lib/rt64/src/contrib/mupen64plus-win32-deps/SDL2-2.26.3)

target_include_directories(SouthParkRecompiled PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/RecompiledFuncs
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
    ${SDL2_DIR_WIN}/include)

target_link_directories(SouthParkRecompiled PRIVATE ${SDL2_DIR_WIN}/lib/x64)
# mincore.lib: VirtualAlloc2, MapViewOfFile3, UnmapViewOfFile2 (TLB views of RDRAM).
target_link_libraries(SouthParkRecompiled PRIVATE RecompiledFuncs librecomp ultramodern rt64 SDL2 SDL2main Winmm.lib mincore.lib DbgHelp.lib)

if (WIN32)
    add_custom_command(TARGET SouthParkRecompiled POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${SDL2_DIR_WIN}/lib/x64/SDL2.dll"
            "${CMAKE_SOURCE_DIR}/lib/rt64/src/contrib/dxc/bin/x64/dxil.dll"
            "${CMAKE_SOURCE_DIR}/lib/rt64/src/contrib/dxc/bin/x64/dxcompiler.dll"
            $<TARGET_FILE_DIR:SouthParkRecompiled>)
endif()

# No console window. main() stays the entry point (SDL_MAIN_HANDLED). Output still reaches
# a redirect or pipe; without one the game writes <data>/logs/southpark.log.
if (WIN32)
    target_link_options(SouthParkRecompiled PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup /PDBALTPATH:SouthParkRecompiled.pdb)
endif()
