#!/bin/bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
cd "${REPO_ROOT}"

if [ -e ./ffmpeg-kit ]; then
    cd ffmpeg-kit
    git reset --hard
    git clean -fd
    git pull --ff-only || true
else
    git clone --depth 1 https://github.com/arthenica/ffmpeg-kit
    cd ffmpeg-kit
fi

git apply --reject --whitespace=fix "${SCRIPT_DIR}/ffmpeg_enable_executable.diff"
bash "${SCRIPT_DIR}/patch_ffmpeg_kit.sh" "${REPO_ROOT}/ffmpeg-kit"
