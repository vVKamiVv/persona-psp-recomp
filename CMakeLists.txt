cmake_minimum_required(VERSION 3.16)
project(persona_recomp C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# On a non-UTF-8 code page (e.g. 932, Japanese), MSVC misreads UTF-8 sources without /utf-8.
if(MSVC)
    add_compile_options(/utf-8)
endif()

# Linux and macOS releases: the renderer, SDL3, FFmpeg and their C++ in one shared library, so the compiler
# the launcher ships (zig) links only C on the player's PC, without Apple's SDK (launcher/scripts/setup-kit.sh).
option(PERSONA_RUNTIME_SHARED "The renderer, SDL3 and FFmpeg as one shared library (Linux, macOS)" OFF)
if(PERSONA_RUNTIME_SHARED)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()

# Persona's threads wait on each other; psprecomp's inline mode stops at the first such wait.
set(PSPRECOMP_REAL_THREADS ON CACHE BOOL "Cooperative host threads (required by Persona)")
add_subdirectory(external/psprecomp)
add_subdirectory(third_party/at3_standalone)   # LGPL-2.1+: the music decoder
# RetroAchievements in casual mode (src/ra_persona.c): the RecompAchievements SDK and its rcheevos.
set(RL_ACH_RETROACHIEVEMENTS ON CACHE BOOL "RetroAchievements in the SDK (required by Persona)" FORCE)
add_subdirectory(external/RecompAchievements/sdk rl_achievements)

# The port's own code, the host: everything but the game's. It builds without the game, so CI and
# the release's setup kit (launcher/scripts/setup-kit.ps1) take it from here.
add_library(persona_host OBJECT src/main.c src/hle_persona.c src/io_persona.c src/mpeg_persona.c src/atrac_persona.c src/savedata_persona.c src/audio_persona.c src/overlay_persona.c src/camera_persona.c src/ppsspp_save.c src/vcdiff.c src/mods_persona.c src/ra_persona.c)
target_link_libraries(persona_host PUBLIC psprecomp at3_standalone allegrex_core rl_achievements)
# The release's version, for RetroAchievements' User-Agent: the launcher's, which every release sets.
file(STRINGS launcher/Cargo.toml PERSONA_VERSION REGEX "^version = " LIMIT_COUNT 1)
string(REGEX REPLACE "^version = \"([^\"]+)\".*" "\\1" PERSONA_VERSION "${PERSONA_VERSION}")
target_compile_definitions(persona_host PRIVATE PERSONA_VERSION="${PERSONA_VERSION}")
if(WIN32)
    target_link_libraries(persona_host PUBLIC winmm)
endif()

# Movies need FFmpeg's H.264 decoder: point FFMPEG_DIR at a folder with include/ and lib/
# (e.g. ppsspp-ffmpeg's Windows/x86_64). Without it, movies are skipped.
set(FFMPEG_DIR "" CACHE PATH "FFmpeg (avcodec, avutil) with include/ and lib/")
if(FFMPEG_DIR)
    find_library(AVCODEC_LIB NAMES avcodec PATHS ${FFMPEG_DIR}/lib NO_DEFAULT_PATH REQUIRED)
    find_library(AVUTIL_LIB  NAMES avutil  PATHS ${FFMPEG_DIR}/lib NO_DEFAULT_PATH REQUIRED)
    target_include_directories(persona_host PRIVATE ${FFMPEG_DIR}/include)
    target_compile_definitions(persona_host PRIVATE PERSONA_HAVE_FFMPEG)
    if(NOT PERSONA_RUNTIME_SHARED)
        target_link_libraries(persona_host PUBLIC ${AVCODEC_LIB} ${AVUTIL_LIB})
    endif()
    if(WIN32)
        target_link_libraries(persona_host PUBLIC bcrypt)
    endif()
endif()

# The SDL3 window, gamepad, audio and GPU backend from BaiserPortableRenderer: point
# PERSONA_BAISER_DIR at its checkout. Without it, the Win32 window and waveOut are used.
set(PERSONA_BAISER_DIR "" CACHE PATH "BaiserPortableRenderer checkout (optional)")
if(PERSONA_BAISER_DIR)
    set(BPR_PSPRECOMP_DIR ${CMAKE_SOURCE_DIR}/external/psprecomp CACHE PATH "" FORCE)
    set(BPR_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    add_subdirectory(${PERSONA_BAISER_DIR} baiser)
    target_compile_definitions(persona_host PRIVATE PERSONA_BAISER)
    if(PERSONA_RUNTIME_SHARED)
        # Every object of these libraries goes in, so the host finds all it calls. The renderer calls
        # psprecomp, which stays in the game: those symbols come from the program that loads the library.
        set(_whole $<TARGET_FILE:baiser> $<TARGET_FILE:baiser_prims> $<TARGET_FILE:baiser_deps> ${AVCODEC_LIB} ${AVUTIL_LIB})
        add_library(persona_runtime SHARED cmake/persona_runtime.c)
        add_dependencies(persona_runtime baiser baiser_prims baiser_deps)
        # linked as C++, so the C++ library the renderer needs comes along
        set_target_properties(persona_runtime PROPERTIES LINKER_LANGUAGE CXX)
        if(APPLE)
            list(TRANSFORM _whole PREPEND "-Wl,-force_load,")
            target_link_options(persona_runtime PRIVATE -undefined dynamic_lookup)
            set_target_properties(persona_runtime PROPERTIES INSTALL_NAME_DIR "@rpath")
        else()
            set(_whole -Wl,--whole-archive ${_whole} -Wl,--no-whole-archive)
            target_link_options(persona_runtime PRIVATE -static-libstdc++ -static-libgcc)
        endif()
        target_link_libraries(persona_runtime PRIVATE ${_whole} SDL3::SDL3-static)
        target_include_directories(persona_host PRIVATE $<TARGET_PROPERTY:baiser,INTERFACE_INCLUDE_DIRECTORIES>)
        target_link_libraries(persona_host PUBLIC persona_runtime)
    else()
        target_link_libraries(persona_host PUBLIC baiser)
    endif()
endif()

# The game: C generated from the player's own EBOOT by `allegrexrecomp emit` (see docs/building.md), linked
# with the host. Without generated/ only the host, the recompiler and the tests are built.
file(GLOB PERSONA_GENERATED CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/generated/*.c)
option(PERSONA_HOST_ONLY "Build only the host, even with generated/ there" OFF)
if(PERSONA_GENERATED AND NOT PERSONA_HOST_ONLY)
    add_library(persona_generated STATIC ${PERSONA_GENERATED})
    target_include_directories(persona_generated PRIVATE ${CMAKE_SOURCE_DIR}/generated)
    target_link_libraries(persona_generated PUBLIC psprecomp)
    if(MSVC)
        # Generated code is machine-translated: signed/unsigned and unused-label noise is expected.
        target_compile_options(persona_generated PRIVATE /W1)
    endif()
    # Records function entries and the last loop branch, so a hang or crash says where it was. Slower.
    option(PERSONA_TRACE "Build the generated code with psprecomp's function trace" OFF)
    if(PERSONA_TRACE)
        target_compile_definitions(persona_generated PRIVATE PSPRECOMP_TRACE)
    endif()
    add_executable(persona)
    target_link_libraries(persona PRIVATE persona_host persona_generated)
    if(TARGET persona_runtime)
        # all of psprecomp, exported: the runtime library calls parts of it the game never does
        set_target_properties(persona PROPERTIES ENABLE_EXPORTS ON)
        if(APPLE)
            target_link_options(persona PRIVATE -Wl,-force_load,$<TARGET_FILE:psprecomp>)
        else()
            target_link_options(persona PRIVATE -Wl,--whole-archive $<TARGET_FILE:psprecomp> -Wl,--no-whole-archive)
        endif()
    endif()
else()
    message(STATUS "generated/ is empty: building the host without the game (see docs/building.md to add it)")
endif()

# Host-side tests: no game code, so they run without generated/ being linked in.
enable_testing()
add_executable(test_savedata tests/test_savedata.c src/savedata_persona.c src/hle_persona.c src/overlay_persona.c src/ppsspp_save.c)
target_link_libraries(test_savedata PRIVATE psprecomp allegrex_core)
add_test(NAME savedata COMMAND test_savedata)
add_executable(test_vcdiff tests/test_vcdiff.c src/vcdiff.c)
add_test(NAME vcdiff COMMAND test_vcdiff)
# The sound output's volumes and ring, without a device.
add_executable(test_audio tests/test_audio.c)
target_link_libraries(test_audio PRIVATE psprecomp allegrex_core)
add_test(NAME audio COMMAND test_audio)
# The disc's directory, mods, sceIoOpen, ATRAC and PARAM.SFO parsers on an image the test builds; once without mods, once with.
add_executable(test_io_mods tests/test_io_mods.c src/mods_persona.c src/vcdiff.c)
target_link_libraries(test_io_mods PRIVATE psprecomp allegrex_core at3_standalone)
add_test(NAME io_mods COMMAND test_io_mods)
add_test(NAME io_mods_with_mods COMMAND test_io_mods mods)
# The GPU renderer against the software on GE features Persona's scenes don't
# use; it writes the two pictures of every frame that differs at all to the
# build folder, and the test fails on any. The second run draws with the GPU
# alone, and VRAM read back must be what the software left there in the first.
if(PERSONA_BAISER_DIR)
    add_executable(test_bpr_features tests/test_bpr_features.c)
    target_link_libraries(test_bpr_features PRIVATE baiser psprecomp)
    add_test(NAME bpr_features COMMAND test_bpr_features)
    set_tests_properties(bpr_features PROPERTIES FIXTURES_SETUP bpr_reads ENVIRONMENT
        "BPR_CHECK=1;BPR_REDRAW_CHECK=1;BPR_CHECK_DIR=${CMAKE_CURRENT_BINARY_DIR};BPR_CHECK_MIN=0;BPR_FEATURES_READS=${CMAKE_CURRENT_BINARY_DIR}/bpr_reads.txt")
    add_test(NAME bpr_features_written COMMAND test_bpr_features)
    set_tests_properties(bpr_features_written PROPERTIES FIXTURES_REQUIRED bpr_reads ENVIRONMENT
        "BPR_REDRAW_CHECK=1;BPR_CHECK_DIR=${CMAKE_CURRENT_BINARY_DIR};BPR_FEATURES_READS=${CMAKE_CURRENT_BINARY_DIR}/bpr_reads.txt")
    # Drawn twice as large, and with 4x MSAA: the GPU's own interpolation and edges, within a tolerance.
    foreach(opt 2x:2,1 msaa:1,4)
        string(REPLACE ":" ";" opt "${opt}")
        list(GET opt 0 name)
        list(GET opt 1 value)
        file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/bpr_${name})
        add_test(NAME bpr_features_${name} COMMAND test_bpr_features)
        set_tests_properties(bpr_features_${name} PROPERTIES DEPENDS bpr_features_written ENVIRONMENT
            "BPR_CHECK=1;BPR_REDRAW_CHECK=1;BPR_CHECK_DIR=${CMAKE_CURRENT_BINARY_DIR}/bpr_${name};BPR_CHECK_MIN=0;BPR_FEATURES_READS=-;BPR_FEATURES_OPTIONS=${value}")
    endforeach()
endif()
