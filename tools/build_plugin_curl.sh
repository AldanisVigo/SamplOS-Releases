#!/bin/sh
# SPDX-License-Identifier: AGPL-3.0-only
# Build the on-device HTTPS client into the release builder.
set -eu

prefix=$1
archive=$2
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM
tar -xf "$archive" -C "$tmp"
cd "$tmp"/curl-8.24.0
./configure --prefix="$prefix" --disable-shared --enable-static --with-openssl \
    --disable-ftp --disable-file --disable-ldap --disable-ldaps --disable-rtsp \
    --disable-dict --disable-telnet --disable-tftp --disable-pop3 --disable-imap \
    --disable-smtp --disable-gopher --disable-mqtt --disable-smb --disable-manual \
    --without-zlib --without-brotli --without-zstd --without-libpsl --without-libidn2 \
    --without-libssh2 --without-libssh --without-librtmp --without-nghttp2 \
    --without-gssapi --disable-dependency-tracking --without-ca-bundle --without-ca-path
make -j4
make install
