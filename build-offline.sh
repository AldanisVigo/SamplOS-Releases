#!/bin/sh
set -eu
cd "$(dirname "$0")"
python3 tools/offline_check.py
if ! docker image inspect opensampl-builder:local >/dev/null 2>&1; then
  docker load -i build/offline/opensampl-builder-arm64.tar
fi
docker run --rm --platform linux/arm64 -v "$PWD:/work" opensampl-builder:local \
 sh -c 'make -j4 && python3 -m unittest discover -s tests -v && build/sample-base --self-test build/test.wav && build/sample-base --preview build/preview.png && build/sample-base --preview-recorder build/preview-recorder.png && build/sample-base --preview-lights build/preview-lights.png && build/sample-base --preview-pads build/preview-pads.png && build/sample-base --preview-seq build/preview-seq.png && build/sample-base --preview-system build/preview-system.png'
