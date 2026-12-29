#!/bin/sh
# Builds the firmware for every board it differs on.
#
#   tools/movie/build-movie.sh [output directory, default movie-builds]
#
# PREFIX selects the toolchain, as for make.

set -eu

cd "$(dirname "$0")/../.."
out=${1:-movie-builds}
mkdir -p "$out"

# Each build gets exactly the flags of its board, not what the caller exported
unset HARDWARE_REV1 HARDWARE_REV3 LED_T_PB6 KEY1_ACTIVE_LOW \
	DEBUG BUILD_DIR TARGET

# build <board name> [make variables...]
build() {
	name=$1
	shift
	dir="$out/obj-$name"
	make BUILD_DIR="$dir" "$@" clean >/dev/null 2>&1 || true
	make BUILD_DIR="$dir" "$@" >"$out/$name.log" 2>&1 || {
		tail -n 20 "$out/$name.log"
		echo "build of $name failed, see $out/$name.log" >&2
		exit 1
	}
	cp "$dir/badgekino-ch582.bin" "$out/badgekino-$name.bin"
	rm -rf "$dir" "$out/$name.log"
}

build micro-usb-gen1          HARDWARE_REV1=1
build usb-c-gen2
build usb-c-gen2-2key-key2-top LED_T_PB6=1 KEY1_ACTIVE_LOW=1
build usb-c-gen3              HARDWARE_REV3=1

(cd "$out" && sha256sum badgekino-*.bin > SHA256SUMS)
ls -l "$out"
