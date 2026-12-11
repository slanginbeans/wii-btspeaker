#!/bin/sh
# Builds the app and lays it out for the SD card. Usage: scripts/build.sh [clean]
set -e
cd "$(dirname "$0")/.."

: "${DEVKITPRO:=/opt/devkitpro}"
: "${DEVKITPPC:=$DEVKITPRO/devkitPPC}"
export DEVKITPRO DEVKITPPC

if [ "$1" = clean ]; then
	make clean
	exit 0
fi

make
APP=dist/apps/wiivisualizer
mkdir -p "$APP"
cp boot.dol assets/meta.xml assets/icon.png "$APP/"
