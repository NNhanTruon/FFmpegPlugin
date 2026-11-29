cmake_minimum_required(VERSION 3.16)
project(ffmpeg_plugin_tests C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

enable_testing()

set(CPP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../app/src/main/cpp")

add_library(plugin_core STATIC
    "${CPP_ROOT}/src/diag_log.c"
    "${CPP_ROOT}/src/decoder_selector.c"
    "${CPP_ROOT}/src/gpu_caps.c"
    "${CPP_ROOT}/src/gl_video_renderer.c"
    "${CPP_ROOT}/src/frame_pacer.c"
    "${CPP_ROOT}/src/ffmpeg_runtime.c"
    mock_gl.c
)

target_include_directories(plugin_core PUBLIC
    "${CPP_ROOT}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_compile_options(plugin_core PRIVATE -Wall -Wextra -Werror)
target_link_libraries(plugin_core PRIVATE pthread m)

add_executable(test_decoder_selector test_decoder_selector.c)
target_link_libraries(test_decoder_selector PRIVATE plugin_core)
add_test(NAME decoder_selector COMMAND test_decoder_selector)

add_executable(test_gpu_and_renderer test_gpu_and_renderer.c)
target_link_libraries(test_gpu_and_renderer PRIVATE plugin_core)
add_test(NAME gpu_and_renderer COMMAND test_gpu_and_renderer)

add_executable(test_frame_pacer test_frame_pacer.c)
target_link_libraries(test_frame_pacer PRIVATE plugin_core)
add_test(NAME frame_pacer COMMAND test_frame_pacer)

find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(FFMPEG QUIET libavcodec libavformat libavutil libswscale)
endif()

if(FFMPEG_FOUND)
    message(STATUS "Found host FFmpeg dev libraries: enabling test_ffmpeg_pipeline")
    target_compile_definitions(plugin_core PUBLIC HAVE_FFMPEG_DEV=1)
    target_include_directories(plugin_core PUBLIC ${FFMPEG_INCLUDE_DIRS})
    target_link_libraries(plugin_core PUBLIC ${FFMPEG_LIBRARIES})

    add_executable(test_ffmpeg_pipeline test_ffmpeg_pipeline.c)
    target_link_libraries(test_ffmpeg_pipeline PRIVATE plugin_core)
endif()
