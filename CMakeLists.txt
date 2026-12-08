cmake_minimum_required(VERSION 3.24)
project(libafp VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(LIBAFP_BUILD_TESTS "Build libafp unit test suite" ${PROJECT_IS_TOP_LEVEL})
option(LIBAFP_BUILD_CLI "Build afp_inspect CLI tool" ${PROJECT_IS_TOP_LEVEL})
option(LIBAFP_BUILD_C_API "Build optional pure-C11 C ABI wrapper (libafp_c)" OFF)
option(LIBAFP_BUILD_GPU_SDL "Build optional SDL3 SDL_GPU rendering backend (Phase 3+)" OFF)
option(LIBAFP_BUILD_VIEWER "Build optional SDL3 cross-platform viewer (Phase 3+)" OFF)
option(LIBAFP_INSTALL "Generate CMake install/export rules" ${PROJECT_IS_TOP_LEVEL})

function(libafp_apply_warnings target_name)
    if(MSVC)
        target_compile_options(${target_name} PRIVATE
            /W4
            /WX
            /utf-8
            $<$<COMPILE_LANGUAGE:CXX>:/permissive-;/Zc:__cplusplus>
        )
    else()
        target_compile_options(${target_name} PRIVATE
            -Wall
            -Wextra
            -Wpedantic
            -Werror
        )
    endif()
endfunction()

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/libafp_version.hpp.in"
    "${CMAKE_CURRENT_BINARY_DIR}/generated/libafp/version.hpp"
    @ONLY
)

add_library(libafp_core STATIC
    src/format/ap2.cpp
    src/format/bsi.cpp
    src/format/bytecode.cpp
    src/format/container.cpp
    src/format/ge2d.cpp
    src/format/ifs.cpp
    src/format/kbin.cpp
    src/format/lz.cpp
    src/format/pman.cpp
    src/format/tdxt.cpp
    src/format/texture_decode.cpp
    src/format/txp2.cpp
    src/vm/vm.cpp
    src/vm/interpreter.cpp
    src/stage/loaded_movie.cpp
    src/stage/stage.cpp
    src/render/draw_list.cpp
    src/render/draw_list_validator.cpp
    src/host/host_interface.cpp
)
add_library(libafp::core ALIAS libafp_core)

set_target_properties(libafp_core PROPERTIES EXPORT_NAME core)

target_include_directories(libafp_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/generated>
        $<INSTALL_INTERFACE:include>
)
target_compile_features(libafp_core PUBLIC cxx_std_20)
libafp_apply_warnings(libafp_core)

if(LIBAFP_BUILD_C_API)
    add_library(libafp_c STATIC src/c_api/c_api.cpp)
    add_library(libafp::c_api ALIAS libafp_c)
    set_target_properties(libafp_c PROPERTIES EXPORT_NAME c_api)
    target_include_directories(libafp_c
        PUBLIC
            $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
            $<INSTALL_INTERFACE:include>
    )
    target_link_libraries(libafp_c PRIVATE libafp::core)
    target_compile_features(libafp_c PRIVATE cxx_std_20)
    target_compile_definitions(libafp_c PUBLIC LIBAFP_C_API_STATIC)
    libafp_apply_warnings(libafp_c)
endif()

if(LIBAFP_BUILD_GPU_SDL OR LIBAFP_BUILD_VIEWER)
    include(cmake/GpuSdl.cmake)
endif()

if(LIBAFP_BUILD_CLI)
    add_executable(afp_inspect apps/afp_inspect/main.cpp)
    target_link_libraries(afp_inspect PRIVATE libafp::core)

    target_include_directories(afp_inspect PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/apps/common)
    libafp_apply_warnings(afp_inspect)
endif()

if(LIBAFP_BUILD_TESTS)
    enable_testing()
    add_executable(libafp_unit_tests tests/unit/main.cpp)
    target_link_libraries(libafp_unit_tests PRIVATE libafp::core)
    libafp_apply_warnings(libafp_unit_tests)
    add_test(NAME libafp.unit COMMAND libafp_unit_tests)
    if(LIBAFP_BUILD_C_API)

        add_executable(libafp_c_api_tests tests/c_api/main.c)
        target_link_libraries(libafp_c_api_tests PRIVATE libafp::c_api)
        set_target_properties(libafp_c_api_tests PROPERTIES LINKER_LANGUAGE CXX)
        libafp_apply_warnings(libafp_c_api_tests)
        add_test(NAME libafp.c_api COMMAND libafp_c_api_tests)
    endif()
    if(TARGET afp_inspect)

        add_executable(libafp_inspect_audit_tests tests/inspect_audit/main.cpp)
        target_link_libraries(libafp_inspect_audit_tests PRIVATE libafp::core)
        target_include_directories(libafp_inspect_audit_tests PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/apps/common"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/synthetic")
        libafp_apply_warnings(libafp_inspect_audit_tests)
        target_compile_definitions(libafp_inspect_audit_tests PRIVATE
            LIBAFP_INSPECT_EXE="$<TARGET_FILE:afp_inspect>")
        add_dependencies(libafp_inspect_audit_tests afp_inspect)
        add_test(NAME libafp.inspect_audit COMMAND libafp_inspect_audit_tests)
    endif()
    if(TARGET libafp_gpu_sdl)
        add_executable(libafp_gpu_tests tests/gpu/main.cpp)
        target_link_libraries(libafp_gpu_tests PRIVATE libafp::gpu_sdl)
        libafp_apply_warnings(libafp_gpu_tests)
        add_test(NAME libafp.gpu_readback COMMAND libafp_gpu_tests)
    endif()
    if(TARGET afp_viewer)

        add_executable(libafp_viewer_batch_tests tests/viewer_batch/main.cpp)
        target_link_libraries(libafp_viewer_batch_tests PRIVATE libafp::core)
        target_include_directories(libafp_viewer_batch_tests PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/apps/common"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/synthetic")
        libafp_apply_warnings(libafp_viewer_batch_tests)
        target_compile_definitions(libafp_viewer_batch_tests PRIVATE
            LIBAFP_VIEWER_EXE="$<TARGET_FILE:afp_viewer>"
            LIBAFP_INSPECT_EXE="$<TARGET_FILE:afp_inspect>")
        add_dependencies(libafp_viewer_batch_tests afp_viewer afp_inspect)
        add_test(NAME libafp.viewer_batch COMMAND libafp_viewer_batch_tests)
    endif()
endif()

if(LIBAFP_INSTALL)
    include(GNUInstallDirs)
    include(CMakePackageConfigHelpers)

    set(LIBAFP_INSTALL_GPU_SDL OFF)
    if(TARGET libafp_gpu_sdl AND LIBAFP_SDL3_VIA_FIND_PACKAGE)
        set(LIBAFP_INSTALL_GPU_SDL ON)
    endif()

    install(TARGETS libafp_core
        EXPORT libafpTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    )
    if(LIBAFP_BUILD_C_API)
        install(TARGETS libafp_c
            EXPORT libafpTargets
            ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
            LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
            RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
            INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
        )
    endif()
    if(LIBAFP_INSTALL_GPU_SDL)
        install(TARGETS libafp_gpu_sdl
            EXPORT libafpTargets
            ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
            LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
            RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
            INCLUDES DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
        )
    endif()
    if(LIBAFP_BUILD_CLI)
        install(TARGETS afp_inspect RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    endif()
    if(TARGET afp_viewer)
        install(TARGETS afp_viewer RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    endif()

    install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/include/libafp"
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    )
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/generated/libafp/version.hpp"
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/libafp
    )

    set(LIBAFP_CONFIG_INSTALL_DIR "${CMAKE_INSTALL_LIBDIR}/cmake/libafp")
    install(EXPORT libafpTargets
        FILE libafpTargets.cmake
        NAMESPACE libafp::
        DESTINATION "${LIBAFP_CONFIG_INSTALL_DIR}"
    )
    configure_package_config_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/libafpConfig.cmake.in"
        "${CMAKE_CURRENT_BINARY_DIR}/libafpConfig.cmake"
        INSTALL_DESTINATION "${LIBAFP_CONFIG_INSTALL_DIR}"
    )
    write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/libafpConfigVersion.cmake"
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY SameMajorVersion
    )
    install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/libafpConfig.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/libafpConfigVersion.cmake"
        DESTINATION "${LIBAFP_CONFIG_INSTALL_DIR}"
    )
endif()
