#!/bin/sh
set -eu
menu="${XDG_DATA_HOME:-$HOME/.local/share}/applications"
mkdir -p "$menu"
# Quotes a path for Exec.
quote() {
	printf '"%s"' "$(printf %s "$1" | sed -e 's/\\/\\\\\\\\/g' -e 's/["`$]/\\\\&/g' -e 's/%/%%/g')"
}
cat > "$menu/$INSTALL_PRODUCT.desktop" <<ENTRY
[Desktop Entry]
Type=Application
Name=$INSTALL_PRODUCT
Exec=$(quote "$INSTALL_LOCATION_ExampleLocation/$INSTALL_PRODUCT")
Categories=AudioVideo;
Actions=uninstall;

[Desktop Action uninstall]
Name=Uninstall
Exec=$(quote "$INSTALL_UNINSTALLER")
ENTRY
