#!/usr/bin/env bash
# Builds the libraries NXGallery needs (FFmpeg for clip playback, mbedtls for HTTPS updates)
# for the Nintendo Switch and installs them into $PREFIX (default: $DEVKITPRO/portlibs/switch).
# Uses the same patches as the official devkitPro packages.
set -euo pipefail
: "${DEVKITPRO:=/opt/devkitpro}"
PREFIX="${1:-$DEVKITPRO/portlibs/switch}"
WORK="${WORK:-/tmp/nxgallery-deps}"
JOBS="$(nproc 2>/dev/null || echo 2)"
export PATH="$DEVKITPRO/devkitA64/bin:$PATH"

mkdir -p "$WORK" "$PREFIX/include" "$PREFIX/lib"
cd "$WORK"

# git clone with retries (network hiccups happen on CI runners)
clone() {
  local dest="${@: -1}"
  for i in 1 2 3 4 5; do
    rm -rf "$dest"
    git clone -q "$@" && return 0
    echo "clone failed, retrying in $((i * 10)) s..." >&2
    sleep $((i * 10))
  done
  return 1
}

if [ ! -d pp ]; then
  clone --depth 1 --filter=blob:none --sparse https://github.com/devkitPro/pacman-packages pp
  for i in 1 2 3 4 5; do git -C pp sparse-checkout set switch/ffmpeg switch/mbedtls && break; sleep $((i * 10)); done
  [ -f pp/switch/ffmpeg/ffmpeg-7.1.patch ] || { echo "could not fetch devkitPro patches" >&2; exit 1; }
fi

ARCHFLAGS="-D__SWITCH__ -O2 -march=armv8-a -mtune=cortex-a57 -mtp=soft -fPIC -ftls-model=local-exec -I$DEVKITPRO/libnx/include"

# ---- mbedtls 2.28.10 ----
if [ ! -f "$PREFIX/lib/libmbedtls.a" ] || [ ! -d "$PREFIX/include/mbedtls" ]; then
  clone --depth 1 --branch v2.28.10 https://github.com/Mbed-TLS/mbedtls mbedtls
  ( cd mbedtls
    patch -Np1 -i ../pp/switch/mbedtls/mbedtls-2.28.10.patch
    python3 scripts/config.py set MBEDTLS_ENTROPY_HARDWARE_ALT
    python3 scripts/config.py set MBEDTLS_NO_PLATFORM_ENTROPY
    python3 scripts/config.py unset MBEDTLS_SELF_TEST
    make -j"$JOBS" -C library CC=aarch64-none-elf-gcc AR=aarch64-none-elf-ar \
      CFLAGS="$ARCHFLAGS -fzero-init-padding-bits=unions -I../include" static
    cp -r include/mbedtls "$PREFIX/include/"
    cp library/libmbedtls.a library/libmbedx509.a library/libmbedcrypto.a "$PREFIX/lib/" )
fi

# ---- FFmpeg 7.1 (LGPL, only what is needed for album clips: H.264 + AAC in MP4) ----
if [ ! -f "$PREFIX/lib/libavformat.a" ]; then
  clone --depth 1 --branch n7.1 https://github.com/FFmpeg/FFmpeg ffmpeg
  ( cd ffmpeg
    patch -Np1 -i ../pp/switch/ffmpeg/ffmpeg-7.1.patch
    ./configure --prefix="$PREFIX" --disable-shared --enable-static \
      --cross-prefix=aarch64-none-elf- --enable-cross-compile --arch=aarch64 --cpu=cortex-a57 --target-os=horizon --enable-pic \
      --extra-cflags="$ARCHFLAGS -D_GNU_SOURCE" \
      --extra-ldflags="-specs=$DEVKITPRO/libnx/switch.specs -fPIE -L$DEVKITPRO/libnx/lib" --extra-libs="-lnx" \
      --disable-runtime-cpudetect --disable-programs --disable-debug --disable-doc --disable-autodetect --enable-asm --enable-neon \
      --disable-everything --disable-network --disable-avdevice --disable-avfilter \
      --enable-decoder=h264,aac --enable-demuxer=mov --enable-parser=h264,aac --enable-protocol=file \
      --enable-swscale --enable-swresample
    make -j"$JOBS"
    make install )
fi
echo "Dependencies installed in $PREFIX"
