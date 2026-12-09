# Builds the port with zig's clang for x86_64-windows-gnu: the compiler the release ships for setup,
# so the port's own code (built here) and the game's code (built on the player's PC) link together.
# Use: cmake -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/zig-toolchain.cmake -DZIG=<path to zig.exe> ...
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
if(NOT ZIG)
    set(ZIG "$ENV{ZIG}")
endif()
if(NOT ZIG)
    message(FATAL_ERROR "Set ZIG to zig.exe")
endif()
set(CMAKE_C_COMPILER "${ZIG}")
set(CMAKE_C_COMPILER_ARG1 "cc -target x86_64-windows-gnu")
set(CMAKE_CXX_COMPILER "${ZIG}")
set(CMAKE_CXX_COMPILER_ARG1 "c++ -target x86_64-windows-gnu")
# CMake wants single programs for these: small wrappers, with zig's path written in, in the build folder.
file(TO_NATIVE_PATH "${ZIG}" _zig)
foreach(_tool ar ranlib rc)
    file(WRITE "${CMAKE_BINARY_DIR}/zig-${_tool}.cmd" "@\"${_zig}\" ${_tool} %*\r\n")
endforeach()
set(CMAKE_AR "${CMAKE_BINARY_DIR}/zig-ar.cmd")
set(CMAKE_RANLIB "${CMAKE_BINARY_DIR}/zig-ranlib.cmd")
set(CMAKE_RC_COMPILER "${CMAKE_BINARY_DIR}/zig-rc.cmd")
# The toolchain file runs again in try_compile projects: pass ZIG on.
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES ZIG)
