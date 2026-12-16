#!/bin/sh
# Play a .psyn synth engine in the browser on this computer, without the Tracker.
#
#   tools/synthtest/run.sh synth-plugin-sdk/engines/chip.cpp
#   tools/synthtest/run.sh path/to/my_engine.c [--no-browser]
#
# Uses psyn-omm by Emanuele Lapponi (https://github.com/emanlapponi/psyn-omm). It has no license
# file, so it is not copied into this repo: the first run clones it into tools/synthtest/psyn-omm/
# (ignored by git), at the commit below. Needs python3, cc and clang++ (Xcode command line tools).
# Not supported by the tester: macros, sample slots, randomize patch, pitch bend.
set -e

PSYN_OMM_URL="https://github.com/emanlapponi/psyn-omm.git"
PSYN_OMM_COMMIT="65d67011019b528e91db20024bf7b6e51318da79"

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
DIR="$HERE/psyn-omm"

if [ ! -d "$DIR/.git" ]; then
    echo "Fetching psyn-omm into $DIR"
    git clone -q "$PSYN_OMM_URL" "$DIR"
fi
if [ "$(git -C "$DIR" rev-parse HEAD)" != "$PSYN_OMM_COMMIT" ]; then
    git -C "$DIR" fetch -q origin
    git -C "$DIR" checkout -q "$PSYN_OMM_COMMIT"
fi

if [ $# -eq 0 ]; then
    echo "usage: $0 ENGINE.c|ENGINE.cpp [--port N] [--no-browser]" >&2
    exit 2
fi

# The engine path is taken from where you are; the SDK is this repo's.
ENGINE="$1"; shift
case "$ENGINE" in /*) ;; *) ENGINE="$(pwd)/$ENGINE" ;; esac

PSYN_SDK="$ROOT/synth-plugin-sdk" exec python3 -u "$DIR/psyn_omm.py" "$ENGINE" "$@"
