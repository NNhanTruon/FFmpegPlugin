#!/bin/bash
set -euo pipefail

FFMPEG_KIT_DIR="${1:-$(pwd)}"
FUNC_ANDROID="${FFMPEG_KIT_DIR}/scripts/function-android.sh"

if [ ! -f "${FUNC_ANDROID}" ]; then
    echo "ERROR: ${FUNC_ANDROID} not found"
    exit 1
fi

python3 - "${FUNC_ANDROID}" <<'PY'
import sys
from pathlib import Path

path = Path(sys.argv[1])
text = path.read_text(encoding="utf-8")

old_line = 'echo "${ARCH_FLAGS} ${OPTIMIZATION_FLAGS} ${COMMON_LINKED_LIBS} -Wl,--hash-style=both -Wl,--exclude-libs,libgcc.a -Wl,--exclude-libs,libunwind.a"'
new_line = 'echo "${ARCH_FLAGS} ${OPTIMIZATION_FLAGS} ${COMMON_LINKED_LIBS} -Wl,--hash-style=both -Wl,-z,max-page-size=16384 -Wl,--exclude-libs,libgcc.a -Wl,--exclude-libs,libunwind.a"'

if "max-page-size=16384" not in text:
    if old_line not in text:
        raise SystemExit("ERROR: Could not locate get_ldflags target line in function-android.sh")
    text = text.replace(old_line, new_line, 1)
    path.write_text(text, encoding="utf-8")
    print("Patched function-android.sh for 16KB ELF page alignment (-Wl,-z,max-page-size=16384)")
else:
    print("function-android.sh already patched for 16KB ELF page alignment")
PY
