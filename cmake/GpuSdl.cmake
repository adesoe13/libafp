find_package(SDL3 3.2 CONFIG QUIET)

if(SDL3_FOUND)
    set(LIBAFP_SDL3_VIA_FIND_PACKAGE TRUE)
else()
    set(LIBAFP_SDL3_VIA_FIND_PACKAGE FALSE)
    include(FetchContent)
    set(SDL_TESTS OFF CACHE BOOL "Build SDL's test executables")
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "Build SDL's test library")
    set(SDL_SHARED OFF CACHE BOOL "Build SDL as a shared library")
    set(SDL_STATIC ON CACHE BOOL "Build SDL as a static library")
    FetchContent_Declare(SDL3
        URL https://github.com/libsdl-org/SDL/releases/download/release-3.2.30/SDL3-3.2.30.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(SDL3)
endif()

if(WIN32)
    file(GLOB windows_sdk_tools "$ENV{ProgramFiles\(x86\)}/Windows Kits/10/bin/*/x64")
    list(SORT windows_sdk_tools COMPARE NATURAL ORDER DESCENDING)
endif()
find_program(LIBAFP_DXC NAMES dxc HINTS ${windows_sdk_tools} REQUIRED)

set(shader_source "${PROJECT_SOURCE_DIR}/shaders/afp.hlsl")
set(shader_dir "${CMAKE_CURRENT_BINARY_DIR}/shaders")
file(MAKE_DIRECTORY "${shader_dir}")

function(libafp_shader stage profile format)
    set(stem "${stage}_${format}")
    set(shader_binary "${shader_dir}/${stem}.bin")
    set(shader_header "${shader_dir}/${stem}.inc")
    if(format STREQUAL "msl")
        set(spirv "${shader_dir}/${stem}.spv")
        add_custom_command(OUTPUT "${shader_header}"
            COMMAND "${LIBAFP_DXC}" -T "${profile}" -E "${stage}" -spirv -fvk-use-dx-layout
                -Fo "${spirv}" "${shader_source}"
            COMMAND "${LIBAFP_SPIRV_CROSS}" "${spirv}" --msl --rename-entry-point "${stage}" main0 "${ARGN}"
                --output "${shader_binary}"
            COMMAND "${CMAKE_COMMAND}" "-DINPUT=${shader_binary}" "-DOUTPUT=${shader_header}"
                "-DSYMBOL=${stem}" -P "${PROJECT_SOURCE_DIR}/cmake/EmbedShader.cmake"
            DEPENDS "${shader_source}" "${PROJECT_SOURCE_DIR}/cmake/EmbedShader.cmake"
            VERBATIM)
    else()
        add_custom_command(OUTPUT "${shader_header}"
            COMMAND "${LIBAFP_DXC}" -T "${profile}" -E "${stage}" ${ARGN}
                -Fo "${shader_binary}" "${shader_source}"
            COMMAND "${CMAKE_COMMAND}" "-DINPUT=${shader_binary}" "-DOUTPUT=${shader_header}"
                "-DSYMBOL=${stem}" -P "${PROJECT_SOURCE_DIR}/cmake/EmbedShader.cmake"
            DEPENDS "${shader_source}" "${PROJECT_SOURCE_DIR}/cmake/EmbedShader.cmake"
            VERBATIM)
    endif()
    target_sources(libafp_gpu_sdl PRIVATE "${shader_header}")
endfunction()

add_library(libafp_gpu_sdl STATIC src/gpu_sdl/renderer.cpp src/gpu_sdl/package_loader.cpp)
add_library(libafp::gpu_sdl ALIAS libafp_gpu_sdl)
set_target_properties(libafp_gpu_sdl PROPERTIES EXPORT_NAME gpu_sdl)
target_link_libraries(libafp_gpu_sdl PUBLIC libafp::core SDL3::SDL3)
target_include_directories(libafp_gpu_sdl PRIVATE "${shader_dir}")
libafp_apply_warnings(libafp_gpu_sdl)

if(WIN32)
    libafp_shader(vs_main vs_6_0 dxil)
    libafp_shader(ps_main ps_6_0 dxil)
    target_compile_definitions(libafp_gpu_sdl PRIVATE LIBAFP_SHADER_DXIL)
endif()
if(APPLE)
    find_program(LIBAFP_SPIRV_CROSS NAMES spirv-cross REQUIRED)
    libafp_shader(vs_main vs_6_0 msl vert)
    libafp_shader(ps_main ps_6_0 msl frag)
    target_compile_definitions(libafp_gpu_sdl PRIVATE LIBAFP_SHADER_MSL)
elseif(NOT WIN32)
    libafp_shader(vs_main vs_6_0 spirv -spirv -fvk-use-dx-layout)
    libafp_shader(ps_main ps_6_0 spirv -spirv -fvk-use-dx-layout)
    target_compile_definitions(libafp_gpu_sdl PRIVATE LIBAFP_SHADER_SPIRV)
endif()

if(LIBAFP_BUILD_VIEWER)
    add_executable(afp_viewer apps/afp_viewer/main.cpp)
    target_link_libraries(afp_viewer PRIVATE libafp::gpu_sdl)

    target_include_directories(afp_viewer PRIVATE "${PROJECT_SOURCE_DIR}/apps/common")
    libafp_apply_warnings(afp_viewer)
endif()
