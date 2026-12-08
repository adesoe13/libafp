cmake_minimum_required(VERSION 3.24)
project(libafp_consumer LANGUAGES C CXX)

find_package(libafp 0.1 CONFIG REQUIRED)

if(NOT TARGET libafp::core)
    message(FATAL_ERROR "libafp::core target missing from installed package")
endif()
if(NOT TARGET libafp::c_api)
    message(FATAL_ERROR "libafp::c_api target missing (build libafp with LIBAFP_BUILD_C_API=ON)")
endif()

add_executable(consumer_cpp main.cpp)
target_link_libraries(consumer_cpp PRIVATE libafp::core)
target_compile_features(consumer_cpp PRIVATE cxx_std_20)

add_executable(consumer_c main.c)
target_link_libraries(consumer_c PRIVATE libafp::c_api)
set_target_properties(consumer_c PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
    LINKER_LANGUAGE CXX
)
