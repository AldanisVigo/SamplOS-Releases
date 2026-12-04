#!/bin/sh
# One-time online preparation on a Mac with Docker Desktop running.
set -eu
cd "$(dirname "$0")"
command -v python3 >/dev/null || { echo 'Python 3 required'; exit 1; }
command -v docker >/dev/null || { echo 'Docker Desktop required'; exit 1; }
command -v git >/dev/null || { echo 'Git required'; exit 1; }
python3 tools/dependencies.py
mkdir -p build/offline
# Build and export the exact ARM64 toolchain image for later offline builds.
docker build --platform linux/arm64 -t opensampl-builder:local tools
docker save -o build/offline/opensampl-builder-arm64.tar opensampl-builder:local
python3 tools/offline_check.py
printf '\nDependencies staged. Offline builds: ./build-offline.sh\n'
