#!/bin/sh
cd "$(dirname "$0")" || exit 1
export LD_LIBRARY_PATH="/usr/trimui/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
./orbit_controller --handheld > launch.log 2>&1
