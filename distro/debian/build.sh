#!/bin/bash
set -euo pipefail

outDir="$1"
if [ -z "${outDir:-}" ] || [ ! -d "$outDir" ]; then
  echo "Usage: $0 OUT_DIR" >&2
  exit 1
fi

sourceDir=$(cd "$(dirname "$0")/../.." && pwd)
pkgName=xfce4-brightness-applet
version=$(cat "$sourceDir/VERSION")
arch=$(dpkg --print-architecture)
multiarch=$(dpkg-architecture -qDEB_HOST_MULTIARCH)

tmpDir="$outDir/tmp-debian"

rm -rf "$tmpDir"
mkdir -p "$tmpDir/DEBIAN"

make -C "$sourceDir" clean >/dev/null 2>&1 || true
make -C "$sourceDir"
make -C "$sourceDir" install \
  DESTDIR="$tmpDir" \
  PREFIX=/usr \
  LIBDIR="/usr/lib/$multiarch"

installedSize=$(du -ks "$tmpDir/usr" | cut -f1)

cat > "$tmpDir/DEBIAN/control" <<EOF
Package: $pkgName
Version: $version
Architecture: $arch
Maintainer: Saeed Rasooli <saeed.gnu@gmail.com>
Section: xfce
Priority: optional
Installed-Size: $installedSize
Depends: libc6, libglib2.0-0 | libglib2.0-0t64, libgtk-3-0 | libgtk-3-0t64, libxfce4panel-2.0-4 | libxfce4panel-2.0-4t64, libxfce4util7 | libxfce4util7t64, libx11-6, libxrandr2, x11-xserver-utils
Recommends: wl-gammactl
Description: Brightness applet for the Xfce4 panel
 Adjusts the brightness of each connected monitor from a panel popup.
 Uses xrandr on X11 and wl-gammactl on wlroots Wayland sessions. Also
 provides the xfce4-brightness-ctl command for keyboard shortcuts.
EOF

chmod 644 "$tmpDir/DEBIAN/control"

pkgPath="$outDir/${pkgName}_${version}_${arch}.deb"
dpkg-deb --root-owner-group --build "$tmpDir" "$pkgPath"

rm -rf "$tmpDir"
ls -l "$pkgPath"
