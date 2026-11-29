cmake_minimum_required(VERSION 3.18.1)
project(ffmpeg_bridge C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(BRIDGE_SOURCES
    src/diag_log.c
    src/decoder_selector.c
    src/gpu_caps.c
    src/gl_video_renderer.c
    src/frame_pacer.c
    src/ffmpeg_runtime.c
    src/jni_bridge.c
)

add_library(ffmpeg_bridge SHARED ${BRIDGE_SOURCES})

target_include_directories(ffmpeg_bridge PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_options(ffmpeg_bridge PRIVATE
    -Wall -Wextra -Werror=implicit-function-declaration
)

# Android 15+ 16 KB page-size alignment + self-contained $ORIGIN rpath
set(CMAKE_SKIP_RPATH FALSE)
set(CMAKE_SKIP_BUILD_RPATH FALSE)
set(CMAKE_SKIP_INSTALL_RPATH FALSE)

set_target_properties(ffmpeg_bridge PROPERTIES
    BUILD_RPATH "\$ORIGIN"
    INSTALL_RPATH "\$ORIGIN"
    BUILD_WITH_INSTALL_RPATH TRUE
)

target_link_options(ffmpeg_bridge PRIVATE
    -Wl,-z,max-page-size=16384
    -Wl,--enable-new-dtags
)

find_library(LOG_LIB log)
find_library(EGL_LIB EGL)
find_library(GLESV2_LIB GLESv2)
find_library(ANDROID_LIB android)

target_link_libraries(ffmpeg_bridge
    ${LOG_LIB}
    ${EGL_LIB}
    ${GLESV2_LIB}
    ${ANDROID_LIB}
    dl
)

# Link directly against built FFmpeg headers & shared libraries if build_libs.sh has run
set(FFMPEG_INC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/ffmpeg/include/${ANDROID_ABI}")
set(FFMPEG_LIB_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../jniLibs/${ANDROID_ABI}")

if(EXISTS "${FFMPEG_INC_DIR}/libavcodec/avcodec.h" AND EXISTS "${FFMPEG_LIB_DIR}/libavcodec.so")
    message(STATUS "Linking ffmpeg_bridge against FFmpeg headers and libs for ${ANDROID_ABI}")
    target_compile_definitions(ffmpeg_bridge PRIVATE HAVE_FFMPEG_DEV=1)
    target_include_directories(ffmpeg_bridge PRIVATE "${FFMPEG_INC_DIR}")
    target_link_libraries(ffmpeg_bridge
        "${FFMPEG_LIB_DIR}/libavcodec.so"
        "${FFMPEG_LIB_DIR}/libavformat.so"
        "${FFMPEG_LIB_DIR}/libavutil.so"
        "${FFMPEG_LIB_DIR}/libswscale.so"
    )
else()
    message(STATUS "FFmpeg dev headers not present for ${ANDROID_ABI}; building bridge in runtime dlopen mode")
endif()
