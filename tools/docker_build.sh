#!/bin/sh
# Same steps as RiftWii/snes9xrx-nightly (.github/workflows/nightly.yml),
# run from the repository root mounted at /repo.
set -e

mkdir -p /work && cp -r /repo/. /work
cd /work
export PATH="$DEVKITPRO/portlibs/ppc/bin:$DEVKITPPC/bin:$PATH"
if ! command -v freetype-config >/dev/null; then
  mkdir -p /tmp/bin
  printf '#!/bin/sh\nexec powerpc-eabi-pkg-config freetype2 "$@"\n' > /tmp/bin/freetype-config
  chmod +x /tmp/bin/freetype-config
  export PATH="/tmp/bin:$PATH"
fi
(cd /tmp && curl -fsSL https://github.com/michaelrsweet/mxml/releases/download/v2.12/mxml-2.12.tar.gz | tar xz && cd mxml-2.12 &&
  ./configure --host=powerpc-eabi CC=powerpc-eabi-gcc AR=powerpc-eabi-ar RANLIB=powerpc-eabi-ranlib CFLAGS="-O2 -mrvl -mcpu=750 -meabi -mhard-float" --disable-threads --disable-shared --enable-static >/dev/null &&
  make libmxml.a >/dev/null && cp libmxml.a "$DEVKITPRO/portlibs/ppc/lib/" && cp mxml.h "$DEVKITPRO/portlibs/ppc/include/")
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
make -f Makefile.wii -j4
mkdir -p /repo/executables && cp executables/snes9xrx-wii.dol /repo/executables/
echo BUILD_OK
