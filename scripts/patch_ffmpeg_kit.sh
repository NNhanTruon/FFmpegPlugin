#!/bin/bash
set -euo pipefail

FFMPEG_KIT_DIR="${1:-$(pwd)}"
FUNC_ANDROID="${FFMPEG_KIT_DIR}/scripts/function-android.sh"
X265_SCRIPT="${FFMPEG_KIT_DIR}/scripts/android/x265.sh"
TWOLAME_SCRIPT="${FFMPEG_KIT_DIR}/scripts/android/twolame.sh"

if [ ! -f "${FUNC_ANDROID}" ]; then
    echo "ERROR: ${FUNC_ANDROID} not found"
    exit 1
fi

python3 - "${FUNC_ANDROID}" "${X265_SCRIPT}" "${TWOLAME_SCRIPT}" <<'PY'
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

x265_path = Path(sys.argv[2])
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

twolame_path = Path(sys.argv[3])
if twolame_path.exists():
    tl_text = twolame_path.read_text(encoding="utf-8")
    old_tl = "NOCONFIGURE=1 ./autogen.sh || return 1"
    new_tl = "autoreconf -fi || return 1"
    if old_tl in tl_text:
        tl_text = tl_text.replace(old_tl, new_tl, 1)
        twolame_path.write_text(tl_text, encoding="utf-8")
        print("Patched twolame.sh to use autoreconf -fi")
PY
