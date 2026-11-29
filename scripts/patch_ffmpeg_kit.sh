#!/bin/bash
set -euo pipefail

FFMPEG_KIT_DIR="${1:-$(pwd)}"
FUNC_ANDROID="${FFMPEG_KIT_DIR}/scripts/function-android.sh"
FFMPEG_SCRIPT="${FFMPEG_KIT_DIR}/scripts/android/ffmpeg.sh"
X265_SCRIPT="${FFMPEG_KIT_DIR}/scripts/android/x265.sh"
TWOLAME_SCRIPT="${FFMPEG_KIT_DIR}/scripts/android/twolame.sh"

if [ ! -f "${FUNC_ANDROID}" ]; then
    echo "ERROR: ${FUNC_ANDROID} not found"
    exit 1
fi

python3 - "${FUNC_ANDROID}" "${FFMPEG_SCRIPT}" "${X265_SCRIPT}" "${TWOLAME_SCRIPT}" <<'PY'
import sys
from pathlib import Path

func_path = Path(sys.argv[1])
text = func_path.read_text(encoding="utf-8")

old_line = 'echo "${ARCH_FLAGS} ${OPTIMIZATION_FLAGS} ${COMMON_LINKED_LIBS} -Wl,--hash-style=both -Wl,--exclude-libs,libgcc.a -Wl,--exclude-libs,libunwind.a"'
new_line = 'echo "${ARCH_FLAGS} ${OPTIMIZATION_FLAGS} ${COMMON_LINKED_LIBS} -Wl,--hash-style=both -Wl,-z,max-page-size=16384 -Wl,--exclude-libs,libgcc.a -Wl,--exclude-libs,libunwind.a"'

if "max-page-size=16384" not in text:
    if old_line not in text:
        raise SystemExit("ERROR: Could not locate get_ldflags target line in function-android.sh")
    text = text.replace(old_line, new_line, 1)
    func_path.write_text(text, encoding="utf-8")
    print("Patched function-android.sh for 16KB ELF page alignment (-Wl,-z,max-page-size=16384)")

ffmpeg_path = Path(sys.argv[2])
if ffmpeg_path.exists():
    ff_text = ffmpeg_path.read_text(encoding="utf-8")
    cfg_anchor = 'if [[ -z ${NO_OUTPUT_REDIRECTION} ]]; then\n  make -j$(get_cpu_count)'
    rpath_snippet = (
        '# Wrap LD in ffbuild/config.mak so lld emits literal $ORIGIN RUNPATH without make/sh expansion\n'
        'if [ -f ffbuild/config.mak ]; then\n'
        '  ORIG_LD=$(grep "^LD=" ffbuild/config.mak | head -n1 | cut -d= -f2-)\n'
        '  if [ -n "${ORIG_LD}" ] && [ "${ORIG_LD}" != "${PWD}/ffbuild/ld_origin.sh" ]; then\n'
        '    printf \'#!/bin/bash\\nexec %s "$@" -Wl,-rpath,\x27$ORIGIN\x27 -Wl,--enable-new-dtags\\n\' "${ORIG_LD}" > ffbuild/ld_origin.sh\n'
        '    chmod +x ffbuild/ld_origin.sh\n'
        '    sed -i "s|^LD=.*|LD=${PWD}/ffbuild/ld_origin.sh|" ffbuild/config.mak\n'
        '  fi\n'
        'fi\n\n'
        + cfg_anchor
    )
    if "ld_origin.sh" not in ff_text:
        if cfg_anchor not in ff_text:
            raise SystemExit("ERROR: Could not locate make anchor in ffmpeg.sh")
        ff_text = ff_text.replace(cfg_anchor, rpath_snippet, 1)
        ffmpeg_path.write_text(ff_text, encoding="utf-8")
        print("Patched ffmpeg.sh to emit native $ORIGIN RUNPATH via ld_origin.sh")

x265_path = Path(sys.argv[3])
if x265_path.exists():
    x265_text = x265_path.read_text(encoding="utf-8")
    anchor = '${SED_INLINE} \'s/gnu++98/c++11/g\' "${BASEDIR}"/src/"${LIB_NAME}"/source/CMakeLists.txt || return 1'
    cmake4_fix = (
        anchor
        + '\n${SED_INLINE} \'s/cmake_policy(SET CMP0025 OLD)/cmake_policy(SET CMP0025 NEW)/g\' "${BASEDIR}"/src/"${LIB_NAME}"/source/CMakeLists.txt || return 1'
        + '\n${SED_INLINE} \'s/cmake_policy(SET CMP0054 OLD)/cmake_policy(SET CMP0054 NEW)/g\' "${BASEDIR}"/src/"${LIB_NAME}"/source/CMakeLists.txt || return 1'
        + '\n${SED_INLINE} \'s/VERSION 2.8.8/VERSION 3.5/g\' "${BASEDIR}"/src/"${LIB_NAME}"/source/CMakeLists.txt || return 1'
    )
    if "CMP0025 NEW" not in x265_text:
        if anchor not in x265_text:
            raise SystemExit("ERROR: Could not locate anchor in x265.sh")
        x265_text = x265_text.replace(anchor, cmake4_fix, 1)
        x265_text = x265_text.replace("cmake -Wno-dev \\", "cmake -Wno-dev -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \\", 1)
        x265_path.write_text(x265_text, encoding="utf-8")
        print("Patched x265.sh for CMake 4.x compatibility")

twolame_path = Path(sys.argv[4])
if twolame_path.exists():
    tl_text = twolame_path.read_text(encoding="utf-8")
    old_tl = "NOCONFIGURE=1 ./autogen.sh || return 1"
    new_tl = "autoreconf -fi || return 1"
    if old_tl in tl_text:
        tl_text = tl_text.replace(old_tl, new_tl, 1)
        twolame_path.write_text(tl_text, encoding="utf-8")
        print("Patched twolame.sh to use autoreconf -fi")
PY
