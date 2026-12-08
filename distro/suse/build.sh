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

topDir="$outDir/tmp-rpm"
specDir="$topDir/SPECS"
specPath="$specDir/$pkgName.spec"

rm -rf "$topDir"
mkdir -p "$topDir"/{BUILD,BUILDROOT,RPMS,SOURCES,SPECS,SRPMS}

cat > "$specPath" <<EOF
Name:           $pkgName
Version:        $version
Release:        1
Summary:        Brightness applet for the Xfce4 panel
License:        GPL-3.0-or-later
BuildRequires:  gcc
BuildRequires:  make
BuildRequires:  pkgconf-pkg-config
BuildRequires:  xfce4-panel-devel
BuildRequires:  libxfce4ui-devel
BuildRequires:  gtk3-devel
BuildRequires:  libxfce4util-devel
BuildRequires:  libX11-devel
BuildRequires:  libXrandr-devel
BuildRequires:  gdk-pixbuf-devel
BuildRequires:  glib2-devel
BuildRequires:  glib2-tools
BuildRequires:  desktop-file-utils
Recommends:     wl-gammactl
%global debug_package %{nil}
%global source_dir $sourceDir

%description
Adjusts the brightness of each connected monitor from an Xfce4 panel popup.
Uses xrandr on X11 and wl-gammactl on wlroots Wayland sessions. Also provides
the xfce4-brightness-ctl command for keyboard shortcuts.

%build
make -C %{source_dir} %{?_smp_mflags}

%install
rm -rf %{buildroot}
make -C %{source_dir} install DESTDIR=%{buildroot} PREFIX=/usr LIBDIR=%{_libdir}

%files
%{_libdir}/xfce4/panel/plugins/libbrightness.so
%{_datadir}/xfce4/panel/plugins/brightness.desktop
%{_bindir}/xfce4-brightness-ctl

%changelog
* $(LC_ALL=C date +"%a %b %d %Y") Saeed Rasooli <saeed.gnu@gmail.com> - $version-1
- Automated build
EOF

rpmbuild -bb --define "_topdir $topDir" "$specPath"

rpmPath=$(find "$topDir/RPMS" -name "$pkgName-$version-1*.rpm" -print -quit)
if [ -z "$rpmPath" ]; then
  echo "RPM was not produced" >&2
  exit 1
fi

cp "$rpmPath" "$outDir/"
ls -l "$outDir/$(basename "$rpmPath")"
