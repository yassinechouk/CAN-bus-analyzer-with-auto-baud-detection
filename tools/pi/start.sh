#!/bin/sh
# Start (or restart) the ECU simulator in the background. Run as root: sudo sh start.sh [options]
cd "$(dirname "$0")" || exit 1
pkill -f "^python3 -m ecusim" && sleep 0.5   # only the simulator itself, never this script
nohup python3 -m ecusim "$@" > /tmp/ecusim.log 2>&1 < /dev/null &
sleep 1.5
cat /tmp/ecusim.log
