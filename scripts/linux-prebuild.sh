#!/bin/sh
# Builds the launcher, and a library folder that makes the linker take the small XCB helper libraries from their static
# archives. Many desktops do not have those installed (libxcb-cursor above all), and the wizard has to start without them.
set -eu
output=$1
static=$2
mkdir -p "$output" "$static"
"${CC:-cc}" -static -Os -s -Wall -Wextra -o "$output/launcher" code/launcher/linux/launcher.c
libraries=$(pkg-config --variable=libdir xcb-cursor)
for name in icccm randr xkb sync xtest; do
    ln -sf "$libraries/libxcb-$name.a" "$static/libxcb-$name.a"
done
cat > "$static/libxcb-cursor.a" <<SCRIPT
INPUT($libraries/libxcb-cursor.a $libraries/libxcb-render-util.a $libraries/libxcb-render.a $libraries/libxcb-image.a $libraries/libxcb-shm.a $libraries/libxcb-util.a)
SCRIPT
