#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-only
# Starts the installed app from the card, as device.py start does: the
# binary and recovery script are checked, copied into a new RAM directory
# and run by a session unit that stops the stock app and starts it again on
# any exit. Only /run changes; on any doubt the stock app keeps running.
set -eu
DIR=$(CDPATH= cd -- "${1:?SD sample-base folder required}" && pwd -P)
if [ "$(cat "$DIR/app" 2>/dev/null)" = opensampl ]; then
    exec >> "$DIR/../OpenSamplOS-boot.log" 2>&1
    echo 'Checking OpenSamplOS release and firmware'
fi
STOCK_HASH=$(sha256sum '/usr/bin/MPC Sample' | cut -d ' ' -f 1)
case "$STOCK_HASH" in
    b6584cba76e416e432ad202509099d34373dc2c3d6a8fb625f5678bf0193b508) ;;
    473fb7260e597e61cc55d9d30595eb9d9aa1304ff1b88960e633ad19457dc91a)
        [ "$(cat "$DIR/app" 2>/dev/null)" = opensampl ] &&
            [ "$(uname -r)" = 6.18.59-imb-2026-10-26-rt9 ] || {
            echo 'Unsupported firmware or application; stock left running' >&2
            exit 1
        }
        ;;
    *) echo 'Unknown stock firmware; stock left running' >&2; exit 1 ;;
esac
(cd "$DIR" && sha256sum -c SHA256SUMS) || { echo 'Card files changed; stock left running' >&2; exit 1; }
APP=$(cat "$DIR/app" 2>/dev/null || echo demos)
case "$APP" in ''|*[!A-Za-z0-9_-]*) echo 'Bad app name' >&2; exit 1 ;; esac
if [ "$APP" = opensampl ]; then
    # The package may be nested under SampleBoot's autorun/mods directory.
    case "$DIR" in
        /media/*/*) relative=${DIR#/media/}; CARD=/media/${relative%%/*} ;;
        *) echo "Package is outside a microSD mount: $DIR" >&2; exit 1 ;;
    esac
    mountpoint -q "$CARD" || {
        echo "microSD is not mounted at $CARD; stock left running" >&2
        exit 1
    }
fi
systemctl is-active --quiet sample-base.service && exit 0
ID=$(tr -d '-' < /proc/sys/kernel/random/uuid | cut -c 1-12)
case "$ID" in ''|*[!0-9a-f]*) echo 'No id for the RAM folder' >&2; exit 1 ;; esac
RELEASE=/run/sample-base-release-sd$ID
mkdir -m 700 "$RELEASE"
# Copy the binary, the recovery script and, if the release has it, sd-update.sh.
FILES="sample-base restore-stock.sh"
[ ! -f "$DIR/sd-update.sh" ] || FILES="$FILES sd-update.sh"
(cd "$DIR" && cp $FILES "$RELEASE/")
(cd "$DIR" && sha256sum $FILES) | (cd "$RELEASE" && sha256sum -c -)
if [ "$APP" = opensampl ]; then
    printf '%s' "$CARD" > "$RELEASE/sd-root"
    if [ -f "$DIR/VERSION" ]; then cp "$DIR/VERSION" "$RELEASE/VERSION"; fi
fi
chmod 755 "$RELEASE/sample-base"
"$RELEASE/sample-base" --self-test "$RELEASE/test.wav" || { echo 'Self-test failed; stock left running' >&2; exit 1; }
OPTION=""
[ "$APP" = demos ] || OPTION=" --app $APP"
cat > /run/systemd/system/sample-base.service <<UNIT
[Unit]
Description=sample-base standalone JUCE instrument (from the SD card)

[Service]
Type=exec
ExecStartPre=/bin/systemctl stop ac50.service
ExecStart=$RELEASE/sample-base$OPTION
ExecStopPost=/bin/sh $RELEASE/restore-stock.sh
Restart=no
TimeoutStartSec=30
TimeoutStopSec=10
RuntimeMaxSec=infinity
UMask=0077
UNIT
ln -s "$RELEASE" /run/sample-base.next && mv -Tf /run/sample-base.next /run/sample-base
systemctl daemon-reload
echo "Starting $APP from RAM"
systemctl start --no-block sample-base.service
