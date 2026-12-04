#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-only
# User-confirmed card entry point for MPC Sample 1.4 Developer Mode.
set -eu
CARD=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd -P)
DIR="$CARD/autorun/sample-base"
exec > "$CARD/OpenSamplOS-boot.log" 2>&1
/bin/sh "$DIR/sd-boot.sh" "$DIR"
