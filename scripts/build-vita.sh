#!/usr/bin/env bash
# VitaSDK 2026.08.1 (GCC 15.2), CMake, Ninja, Git and curl.
set -euo pipefail
cd "$(dirname "$0")/.."

if [[ -z ${VITASDK:-} ]]; then
    if [[ -n ${LOCALAPPDATA:-} ]]; then
        VITASDK="${VITA_PORT_KIT_HOME:-$LOCALAPPDATA/vita-port-kit}/vitasdk-2026.08.1"
    else
        VITASDK=/usr/local/vitasdk
    fi
fi
if command -v cygpath >/dev/null; then
    # Git Bash uses POSIX PATH entries, native CMake reads Windows paths.
    export PATH="$(cygpath -u "$VITASDK")/bin:$PATH"
    VITASDK=$(cygpath -m "$VITASDK")
else
    export PATH="$VITASDK/bin:$PATH"
fi
export VITASDK
if [[ ! -f $VITASDK/share/vita.toolchain.cmake ]]; then
    echo "Set VITASDK to a VitaSDK installation with GCC 15 or newer." >&2
    exit 1
fi
if (( $(arm-vita-eabi-g++ -dumpversion | cut -d. -f1) < 15 )); then
    echo "This build uses C++23. Set VITASDK to the GCC 15 SDK." >&2
    exit 1
fi

bash scripts/fetch-deps.sh
cmake -S . -B build/vita -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" \
    -DCMAKE_BUILD_TYPE=Release '-DCMAKE_CXX_FLAGS_RELEASE=-Os -DNDEBUG'
cmake --build build/vita --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-6}"
echo "Built build/vita/ftl.vpk"
