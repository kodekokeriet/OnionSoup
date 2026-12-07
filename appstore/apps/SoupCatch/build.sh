#!/bin/sh
# Built by the App Store workflow inside the Miyoo toolchain container.
# Soup Catch is the Soup SDK template game (sdk/template): the app files come from there.
set -e
here=$(cd "$(dirname "$0")" && pwd)
cd "$here/../../../sdk/template"
make clean > /dev/null
make PLATFORM=miyoo CROSS_COMPILE="${CROSS_COMPILE:-arm-linux-gnueabihf-}" package > /dev/null
cp dist/SoupCatch/* "$here/"
test -x "$here/game"
