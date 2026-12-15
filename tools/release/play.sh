#!/bin/sh
# Starts the game the setup built into game/ beside this file. RecompLauncher starts this (recomplauncher.json), so its
# start program is in the package from the first moment, before the setup has built game/galaxy.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
if [ ! -x "$here/game/galaxy" ]; then
    echo "game/galaxy is not built yet: run ./setup.sh with --dest $here/game first (README-SETUP.txt)." >&2
    exit 1
fi
cd "$here/game"
exec ./dkb "$@"
