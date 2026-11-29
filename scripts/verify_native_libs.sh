#!/bin/bash
set -euo pipefail

JNILIBS_ROOT="${1:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)/app/src/main/jniLibs}"
READELF_BIN="$(command -v llvm-readelf || command -v readelf || true)"

if [ ! -d "${JNILIBS_ROOT}" ]; then
    echo "ERROR: jniLibs directory not found: ${JNILIBS_ROOT}"
    exit 1
fi

if [ -z "${READELF_BIN}" ]; then
    echo "ERROR: readelf or llvm-readelf is required for ELF validation"
    exit 1
fi

fail=0
abi_count=0

for abi_dir in "${JNILIBS_ROOT}"/*; do
    [ -d "${abi_dir}" ] || continue
    abi="$(basename "${abi_dir}")"
    abi_count=$((abi_count + 1))
    echo "=== Verifying ABI: ${abi} ==="

    for req in libffmpeg.so libffprobe.so; do
        if [ ! -f "${abi_dir}/${req}" ]; then
            echo "ERROR: Missing ${abi}/${req}"
            fail=1
        fi
    done

    for so in "${abi_dir}"/*.so; do
        [ -f "${so}" ] || continue
        name="$(basename "${so}")"

        # 1. Check 16KB (0x4000) LOAD segment alignment on 64-bit ABIs
        bad_align="$("${READELF_BIN}" -lW "${so}" | awk '$1 == "LOAD" && $NF != "0x4000" && $NF != "0x10000" { print $NF; exit }')"
        if [ -n "${bad_align}" ]; then
            if [ "${abi}" = "arm64-v8a" ] || [ "${abi}" = "x86_64" ]; then
                echo "ERROR: ${abi}/${name} has non-16KB LOAD alignment: ${bad_align}"
                fail=1
            fi
        fi

        # 2. Verify valid DT_HASH or DT_GNU_HASH exists (detects patchelf/ELF corruption)
        if ! "${READELF_BIN}" -d "${so}" | grep -qE "\(GNU_HASH\)|\(HASH\)"; then
            echo "ERROR: ${abi}/${name} missing DT_HASH/DT_GNU_HASH (corrupted ELF dynamic table)"
            fail=1
        fi

        # 3. Verify exact [$ORIGIN] DT_RUNPATH on executables & FFmpeg shared libraries
        case "${name}" in
            libffmpeg.so|libffprobe.so|libav*.so|libsw*.so)
                rpath="$("${READELF_BIN}" -d "${so}" | grep -E "RUNPATH|RPATH" || true)"
                if ! echo "${rpath}" | grep -Fq '[$ORIGIN]'; then
                    echo "ERROR: ${abi}/${name} missing exact [\$ORIGIN] RUNPATH (got: ${rpath})"
                    fail=1
                fi
                ;;
        esac
    done

    # 4. Verify MediaCodec & zlib linkage in libavcodec*.so
    avcodec_so="$(find "${abi_dir}" -maxdepth 1 -name 'libavcodec*.so' | head -n 1 || true)"
    if [ -n "${avcodec_so}" ]; then
        needed="$("${READELF_BIN}" -d "${avcodec_so}" | grep NEEDED || true)"
        if ! echo "${needed}" | grep -q "libmediandk.so"; then
            echo "ERROR: ${abi}/$(basename "${avcodec_so}") is NOT linked against libmediandk.so"
            fail=1
        fi
        if ! echo "${needed}" | grep -q "libz.so"; then
            echo "ERROR: ${abi}/$(basename "${avcodec_so}") is NOT linked against libz.so"
            fail=1
        fi
        if ! strings "${avcodec_so}" | grep -q "h264_mediacodec"; then
            echo "ERROR: ${abi}/$(basename "${avcodec_so}") missing h264_mediacodec"
            fail=1
        fi
        if ! strings "${avcodec_so}" | grep -q "hevc_mediacodec"; then
            echo "ERROR: ${abi}/$(basename "${avcodec_so}") missing hevc_mediacodec"
            fail=1
        fi
        if ! strings "${avcodec_so}" | grep -q "libx265"; then
            echo "ERROR: ${abi}/$(basename "${avcodec_so}") missing libx265"
            fail=1
        fi
    else
        echo "ERROR: ${abi} missing libavcodec*.so"
        fail=1
    fi
done

if [ "${abi_count}" -eq 0 ]; then
    echo "ERROR: No ABI directories found in ${JNILIBS_ROOT}"
    exit 1
fi

if [ "${fail}" -ne 0 ]; then
    echo "Native ELF verification FAILED"
    exit 1
fi

echo "Native ELF verification PASSED for ${abi_count} ABI(s)."
