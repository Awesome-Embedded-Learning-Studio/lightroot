#!/bin/sh
set -eu
# BusyBox appends its own flags and CONFIG_EXTRA_* to the inherited flags.
# Do not override the board's .config on either build or install.
export CFLAGS="${CFLAGS:-} -fno-pie -D_FORTIFY_SOURCE=1"
export LDFLAGS="${LDFLAGS:-} -no-pie"
exec make -s ARCH="${LIGHTROOT_ARCH:?}" "$@"
