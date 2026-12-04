#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-only
# Run on ARM64 Linux.
set -eu
ORT_PATH=${1:?Pass the extracted ARM64 ONNX Runtime 1.19.2 directory}
OUTPUT=${2:?Pass the output path for stem-worker}
SOURCE=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
"${CXX:-c++}" -std=c++17 -O3 -Wall -Wextra -Werror \
    -I"$ORT_PATH/include" -I"$SOURCE/../src" "$SOURCE/stem_worker.cpp" -L"$ORT_PATH/lib" -lonnxruntime \
    '-Wl,-rpath,$ORIGIN/lib' -o "$OUTPUT"
