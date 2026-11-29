#!/bin/bash
set -euo pipefail

if [ -z "${ANDROID_SDK_ROOT:-}" ]; then
    echo "ERROR: ANDROID_SDK_ROOT not set"
    exit 1
fi
if [ -z "${ANDROID_NDK_ROOT:-}" ]; then
    echo "ERROR: ANDROID_NDK_ROOT not set"
    exit 1
fi

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
cd "${REPO_ROOT}"

if [ ! -e ./ffmpeg-kit ]; then
    echo "ERROR: No ffmpeg-kit directory. Run ./scripts/setup_environ.sh first."
    exit 1
fi

# Allow FFMPEG_ABIS="arm64-v8a" for fast targeted builds, or default to all 4 ABIs.
FFMPEG_ABIS="${FFMPEG_ABIS:-armeabi-v7a arm64-v8a x86 x86_64}"
ARCH_FLAGS="--disable-arm-v7a"

has_abi() {
    case " ${FFMPEG_ABIS} " in
        *" $1 "*) return 0 ;;
        *) return 1 ;;
    esac
}

if ! has_abi "armeabi-v7a"; then
    ARCH_FLAGS+=" --disable-arm-v7a-neon"
fi
if ! has_abi "arm64-v8a"; then
    ARCH_FLAGS+=" --disable-arm64-v8a"
fi
if ! has_abi "x86"; then
    ARCH_FLAGS+=" --disable-x86"
fi
if ! has_abi "x86_64"; then
    ARCH_FLAGS+=" --disable-x86-64"
fi

export CMAKE_POLICY_VERSION_MINIMUM=3.5
echo "Building FFmpeg-Kit for ABIs: ${FFMPEG_ABIS}"
cd ffmpeg-kit
./android.sh \
    --api-level=24 \
    --no-archive \
    ${ARCH_FLAGS} \
    --enable-gpl \
    --enable-android-media-codec \
    --enable-android-zlib \
    --enable-x264 \
    --enable-x265 \
    --enable-libvpx \
    --enable-dav1d \
    --enable-libtheora \
    --enable-opus \
    --enable-libvorbis \
    --enable-shine \
    --enable-twolame

cd "${REPO_ROOT}"

JNILIBS_ROOT="${REPO_ROOT}/app/src/main/jniLibs"
HEADERS_ROOT="${REPO_ROOT}/app/src/main/cpp/third_party/ffmpeg/include"
mkdir -p "${JNILIBS_ROOT}" "${HEADERS_ROOT}"

copy_libs() {
    local abi="$1"
    local prebuilt_arch="$2"
    local src_base="${REPO_ROOT}/ffmpeg-kit/prebuilt/${prebuilt_arch}/ffmpeg"
    local dst_lib="${JNILIBS_ROOT}/${abi}"
    local dst_inc="${HEADERS_ROOT}/${abi}"

    if [ ! -d "${src_base}/bin" ] || [ ! -d "${src_base}/lib" ]; then
        echo "ERROR: Expected prebuilt FFmpeg outputs missing at ${src_base}"
        exit 1
    fi

    rm -rf "${dst_lib}" "${dst_inc}"
    mkdir -p "${dst_lib}" "${dst_inc}"

    cp -f "${src_base}/bin/ffmpeg" "${dst_lib}/libffmpeg.so"
    cp -f "${src_base}/bin/ffprobe" "${dst_lib}/libffprobe.so"
    find "${src_base}/lib" -maxdepth 1 -name '*.so' -exec cp -f {} "${dst_lib}/" \;

    if [ -f "${REPO_ROOT}/ffmpeg-kit/android/libs/${abi}/libc++_shared.so" ]; then
        cp -f "${REPO_ROOT}/ffmpeg-kit/android/libs/${abi}/libc++_shared.so" "${dst_lib}/"
    fi

    if [ -d "${src_base}/include" ]; then
        cp -a "${src_base}/include/." "${dst_inc}/"
    fi

    if command -v patchelf >/dev/null 2>&1; then
        for so in "${dst_lib}"/*.so; do
            [ -f "${so}" ] || continue
            patchelf --set-rpath '$ORIGIN' "${so}"
        done
    else
        echo "WARNING: patchelf not found; DT_RUNPATH=\$ORIGIN was not applied!"
    fi
}

if has_abi "armeabi-v7a"; then copy_libs "armeabi-v7a" "android-arm-neon"; fi
if has_abi "arm64-v8a";   then copy_libs "arm64-v8a"   "android-arm64"; fi
if has_abi "x86";         then copy_libs "x86"         "android-x86"; fi
if has_abi "x86_64";      then copy_libs "x86_64"      "android-x86_64"; fi

bash "${SCRIPT_DIR}/verify_native_libs.sh" "${JNILIBS_ROOT}"
