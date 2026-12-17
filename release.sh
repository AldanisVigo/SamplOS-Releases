#!/bin/sh
# Build, strip and package an SD boot release.
# OpenSamplOS: ./release.sh v0.1.0 --app opensampl --stem-runtime /path/to/StemRuntime
set -eu
cd "$(dirname "$0")"
[ $# -ge 1 ] || { echo "usage: ./release.sh VERSION [--app demos|opensampl] [--stem-runtime DIR] [--output-dir DIR] [--allow-dirty]" >&2; exit 2; }
./build.sh
docker run --rm --platform linux/arm64 -v "$PWD:/work" sample-base-builder \
    sh -c 'strip -o build/sample-base.release build/sample-base && build/sample-base.release --self-test build/release-test.wav'
python3 tools/make_release.py "$@"
