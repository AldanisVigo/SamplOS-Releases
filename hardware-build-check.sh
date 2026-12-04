#!/bin/sh
# Build gate for OpenSampl MPC Sample. Does not deploy or modify the device.
set -eu
cd "$(dirname "$0")"
mkdir -p build
LOG="build/hardware-build-check.log"
if ! command -v docker >/dev/null 2>&1; then
  echo 'ERROR: Docker Desktop is required. Install/start Docker Desktop on your Mac.' >&2
  exit 1
fi
if ! docker info >/dev/null 2>&1; then
  echo 'ERROR: Docker daemon is not running.' >&2
  exit 1
fi
if ! command -v python3 >/dev/null 2>&1; then
  echo 'ERROR: Python 3 is required.' >&2
  exit 1
fi
printf 'Building ARM64 app and running the full automated build checks...\n'
if ./build.sh >"$LOG" 2>&1; then
  if [ ! -s build/sample-base ]; then
    echo 'ERROR: Build returned success but build/sample-base is missing or empty.' >&2
    exit 1
  fi
  echo 'BUILD AND AUTOMATED CHECKS PASSED'
  echo "Binary: $(pwd)/build/sample-base"
  echo "Log: $(pwd)/$LOG"
  echo 'Do not deploy until startup and control mappings have been reviewed.'
else
  status=$?
  echo "BUILD FAILED (exit $status). Last 65 log lines:" >&2
  tail -65 "$LOG" >&2
  echo "Full log: $(pwd)/$LOG" >&2
  exit "$status"
fi
