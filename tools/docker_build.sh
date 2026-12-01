#!/bin/sh
# Builds Snes9x Lumen with the official devkitPro toolchain, from the repository
# root mounted at /repo:
#   docker run --rm -v "$PWD:/repo" devkitpro/devkitppc:20220821 sh /repo/tools/docker_build.sh
#
# devkitPPC r41, libogc 2.3.1, libfat 1.1.5, Mini-XML 2.11 (all in the image),
# BearSSL 0.6 (downloaded and checked by tools/build_bearssl.sh).
# libogc2 3.x / libogc 3.2.1 builds crashed at random (see docs/USB_Controllers.md).
set -e
mkdir -p /work && cp -a /repo/. /work && cd /work
export PATH="$DEVKITPRO/portlibs/ppc/bin:$DEVKITPPC/bin:$PATH"
# The code reads <file>_size for each embedded file, which this bin2s no longer
# writes: a wrapper adds it. The container is thrown away after the build.
mv "$DEVKITPRO/tools/bin/bin2s" "$DEVKITPRO/tools/bin/bin2s.real"
cat > "$DEVKITPRO/tools/bin/bin2s" <<'WRAP'
#!/bin/sh
out=$("$DEVKITPRO/tools/bin/bin2s.real" "$@") || exit $?
printf '%s\n' "$out"
skip=0
for a in "$@"; do
  if [ $skip = 1 ]; then skip=0; continue; fi
  case "$a" in -a|-H) skip=1; continue;; -*) continue;; esac
  n=$(basename "$a" | sed 's/[^A-Za-z0-9_]/_/g')
  case "$out" in *"${n}_size"*) continue;; esac
  printf '\t.section .rodata\n\t.balign 4\n\t.global %s_size\n%s_size:\n\t.int %s\n' "$n" "$n" "$(wc -c < "$a")"
done
WRAP
chmod +x "$DEVKITPRO/tools/bin/bin2s"
# BearSSL, for the cover downloads (not in the image)
sh tools/build_bearssl.sh
make -f Makefile.wii -j4
mkdir -p /repo/executables
cp executables/snes9xrx-wii.dol /repo/executables/
echo BUILD_OK
