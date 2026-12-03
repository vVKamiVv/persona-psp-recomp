add_library(at3_standalone STATIC
    atrac.cpp atrac3.cpp atrac3plus.cpp atrac3plusdec.cpp atrac3plusdsp.cpp
    get_bits.cpp fft.cpp mem.cpp compat.cpp at3_c.cpp)
target_include_directories(at3_standalone PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}
                                          PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/shim)
set_target_properties(at3_standalone PROPERTIES CXX_STANDARD 17)
if(MSVC)
    target_compile_options(at3_standalone PRIVATE /W1)
endif()
