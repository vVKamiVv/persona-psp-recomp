cmake_minimum_required(VERSION 3.16)
project(persona_recomp C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# On a non-UTF-8 code page (e.g. 932, Japanese), MSVC misreads UTF-8 sources without /utf-8.
if(MSVC)
    add_compile_options(/utf-8)
endif()

# Persona's threads wait on each other; psprecomp's inline mode stops at the first such wait.
set(PSPRECOMP_REAL_THREADS ON CACHE BOOL "Cooperative host threads (required by Persona)")
add_subdirectory(external/psprecomp)
add_subdirectory(third_party/at3_standalone)   # LGPL-2.1+: the music decoder

# The port's own code, the host: everything but the game's. It builds without the game, so CI and
# the release's setup kit (launcher/scripts/setup-kit.ps1) take it from here.
add_library(persona_host OBJECT src/main.c src/hle_persona.c src/io_persona.c src/mpeg_persona.c src/atrac_persona.c src/savedata_persona.c src/audio_persona.c src/overlay_persona.c src/camera_persona.c src/ppsspp_save.c)
target_link_libraries(persona_host PUBLIC psprecomp at3_standalone allegrex_core)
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
    target_link_libraries(persona_host PUBLIC ${AVCODEC_LIB} ${AVUTIL_LIB})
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
    target_link_libraries(persona_host PUBLIC baiser)
    target_compile_definitions(persona_host PRIVATE PERSONA_BAISER)
endif()

# The game: C generated from the player's own EBOOT by `allegrexrecomp emit` (see README), linked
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
else()
    message(STATUS "generated/ is empty: building the host without the game (see README to add it)")
endif()

# Host-side tests: no game code, so they run without generated/ being linked in.
enable_testing()
add_executable(test_savedata tests/test_savedata.c src/savedata_persona.c src/hle_persona.c src/overlay_persona.c src/ppsspp_save.c)
target_link_libraries(test_savedata PRIVATE psprecomp allegrex_core)
add_test(NAME savedata COMMAND test_savedata)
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
