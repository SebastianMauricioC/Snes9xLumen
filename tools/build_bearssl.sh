#!/bin/sh
# Builds BearSSL (https://bearssl.org, MIT license) for the Wii and installs it
# into the toolchain's portlibs, for the cover downloads (source/utils/https.cpp).
# Run inside the devkitPPC image, before make (tools/docker_build.sh does).
set -e
VERSION=0.6
SHA256=6705bba1714961b41a728dfc5debbe348d2966c117649392f8c8139efc83ff14
PREFIX="$DEVKITPRO/portlibs/ppc"
[ -f "$PREFIX/lib/libbearssl.a" ] && exit 0

cd /tmp
curl -fsSL "https://bearssl.org/bearssl-$VERSION.tar.gz" -o bearssl.tar.gz
echo "$SHA256  bearssl.tar.gz" | sha256sum -c -
tar xzf bearssl.tar.gz
cd "bearssl-$VERSION"
mkdir -p obj
for f in $(find src -name '*.c'); do
  "$DEVKITPPC/bin/powerpc-eabi-gcc" -O2 -mrvl -mcpu=750 -meabi -mhard-float \
    -Iinc -Isrc -c "$f" -o "obj/$(echo "$f" | tr / _ | sed 's/\.c$/.o/')"
done
"$DEVKITPPC/bin/powerpc-eabi-ar" rcs "$PREFIX/lib/libbearssl.a" obj/*.o
cp inc/*.h "$PREFIX/include/"
echo "BearSSL $VERSION installed"
