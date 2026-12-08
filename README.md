# Xfce4 Brightness Applet

An external Xfce4 panel plugin that adjusts the brightness of every connected
monitor from a single popup. Clicking the applet opens a small popup next to it
with one row per monitor. Each row has a monitor name, four brightness buttons,
and a percentage label.

```
DP-1           [--] [-]  75%  [+] [++] 
HDMI-1         [--] [-] 100%  [+] [++]
```

The primary monitor is always listed first.

## Features

- One row per monitor: the monitor containing the applet is shown first, then
  the primary monitor, then the remaining monitors.
- Per-row controls in order: `-big_increment`, `-small_increment`,
  brightness label, `+small_increment`, `+big_increment`.
- A final full-width row has two equal-width buttons: **Reset all** (sets each
  monitor to its `default_brightness`, clamped to the configured range) and
  **Open config** (opens `config.toml` in the default editor).
- Brightness range is configurable (default **10% to 300%**).
- All columns are aligned across rows with `GtkSizeGroup`.
- Monitor name is right-aligned; the percentage is centered.
- On X11, brightness is applied by setting the monitor's CRTC gamma ramp
  directly through XRandR (falling back to `xrandr --output <monitor>
  --brightness <value>` if needed).

- Values above 100% are allowed, but results depend on the driver (colours may
  clip at very high values).
- Settings are shared between all applet instances, so having two applets (for
  example one on each monitor) no longer makes them fight over brightness.
- Brightness is re-applied when a monitor is connected or enabled, and checked
  once per second so it survives gamma resets after wake-up, login or mode
  changes.
- Supports X11 via xrandr and Wayland/wlroots via `wl-gammactl`.
- Text-free PNG icons are generated from SVG sources at build time and embedded
  into the plugin binary.

## Popup behaviour

- Left-click the applet to open the popup next to it.
- Left-click the applet again to close it.
- Click anywhere outside the popup to close it.
- The popup is positioned relative to the panel edge and the monitor containing
  the applet.
- If there is not enough room below the applet, the popup opens above it and the
  row order is reversed, so the applet's monitor stays closest to the applet.

## Icon meanings

The four button icons are generated from the SVGs in `icons/`:

| Icon | Source SVG | Meaning |
| --- | --- | --- |
| wide red minus | `icons/minus-5.svg` | decrease by 5% |
| red minus | `icons/minus-1.svg` | decrease by 1% |
| green plus | `icons/plus-1.svg` | increase by 1% |
| large thick green plus | `icons/plus-5.svg` | increase by 5% |

The SVGs are rasterised to PNG with the small `tools/svg2png.c` helper at build
time, bundled into a GResource, and loaded from the plugin binary at runtime.

## Shared state

All applet instances read and write the same state file:

```
~/.config/xfce4/brightness-applet/state.rc
```

Format (a `GKeyFile`):

```ini
[DP-1]
brightness=75

[HDMI-1]
brightness=100
```

The file is written atomically after every adjustment. Other applets poll it
once per second and refresh their labels, which keeps multiple applets
consistent.

On first run after upgrading from an older per-plugin configuration, the old
panel-plugin rc file is used once to seed the shared state file. To start from
scratch, delete the shared file:

```sh
rm ~/.config/xfce4/brightness-applet/state.rc
```

## Configuration

Global configuration lives next to the state file:

```
~/.config/xfce4/brightness-applet/config.toml
```

The file is not created until needed. When you click one of the popup buttons,
**Reset all**, **Open config**, or run an `xfce4-brightness-ctl` action, a
missing file is created with:

```toml
min_brightness = 10
max_brightness = 300
small_increment = 1
big_increment = 5
```

All values are percentages. Brightness is never applied or displayed outside
the `min_brightness`–`max_brightness` range, even if a stored value or a button
press would otherwise go beyond it. The values are read at startup, when the
popup opens, and once per second, so edits take effect without restarting the
panel.

The root `small_increment`/`big_increment` values are defaults. Each monitor can
override them in a section named after the monitor:

```toml
[DP-1]
small_increment = 2
big_increment = 10
default_brightness = 80

[HDMI-1]
small_increment = 1
big_increment = 5
default_brightness = 100
```

Monitor sections are also added only on one of those actions. A newly detected
monitor's section is appended with the per-monitor values **commented out**, so
the root defaults apply until you uncomment and edit them:

```toml
[DP-1]
# small_increment = 1
# big_increment = 5
# default_brightness = 100
```

The four popup buttons and `xfce4-brightness-ctl` use these per-monitor
increments. **Reset all** uses `default_brightness` (100 when unset).

Valid brightness values are between `5` and `1000`. A value outside that range
is ignored and its default is used instead. Older versions of the applet used
fractions (`0.1` = 10%); multiply old values by 100 when migrating.

A warning dialog is shown the next time the applet or one of its buttons is
clicked, explaining which value was ignored. The dialog is re-armed whenever
`config.toml` is modified (detected via its mtime), so fixing an invalid value
and then making it invalid again will show the warning again.

## Wayland support

On a Wayland session, the applet uses `wl-gammactl` (wlr-gamma-control) when it
is available. This is intended for wlroots-based compositors such as sway and
labwc.

- A single **Display** row is shown, because `wl-gammactl` applies its gamma
  table to all outputs, not per monitor.
- Brightness is applied by launching `wl-gammactl -c 1 -b <value> -g 1`; the
  process is kept alive because the gamma setting is tied to the client
  connection. On changes, the previous instance is terminated and a new one is
  started. The PID and last value are stored in
  `~/.config/xfce4/brightness-applet/wayland-gamma.pid` so applet instances and
  the CLI reuse the same process instead of accumulating them.
- Because `wl-gammactl` saturates the gamma table at 1.0, the effective maximum
  brightness on Wayland is 100%.
- If `wl-gammactl` is not installed, or the session is not Wayland, the X11
  xrandr backend is used.

The CLI follows the same logic and uses the same `Display` state entry.

## Command-line helper (keyboard shortcuts)

`xfce4-brightness-ctl` performs the same four actions as the popup buttons. If no
monitor is given, it changes **all connected monitors**; otherwise only the
named monitor is changed.

```
xfce4-brightness-ctl ACTION [MONITOR]
```

| Action | Aliases | Change |
| --- | --- | --- |
| `down` | | -`small_increment` |
| `down-large` | `down-big` | -`big_increment` |
| `up` | | +`small_increment` |
| `up-large` | `up-big` | +`big_increment` |

The increments come from the monitor's config section, falling back to the
root defaults.

Examples:

```sh
xfce4-brightness-ctl down           # -small_increment on all monitors
xfce4-brightness-ctl up-large       # +big_increment on all monitors
xfce4-brightness-ctl up HDMI-1      # +small_increment on HDMI-1 only
xfce4-brightness-ctl down-large DP-1 # -big_increment on DP-1 only
```

The helper reads and writes the same shared state and `config.toml` as the
applet, so values stay in sync and shortcuts are subject to the configured
minimum and maximum. Invalid config values are reported on stderr and ignored.

The executable is installed to `/usr/bin/xfce4-brightness-ctl`. To bind it to a
shortcut in Xfce, open **Settings -> Keyboard -> Application Shortcuts**, add a
command such as `xfce4-brightness-ctl up` or `xfce4-brightness-ctl down HDMI-1`, and assign
a key.

## Project layout

```
configure                       optional --prefix configuration
Makefile                        build, install, uninstall, clean
brightness.desktop              Xfce panel plugin registration
src/brightness-plugin.c         plugin implementation
src/xfce4-brightness-ctl.c      command-line helper for keyboard shortcuts
icons/*.svg                     icon sources
icons/brightness.gresource.xml  GResource manifest
tools/svg2png.c                 build-time SVG -> PNG converter
build/                          generated build artifacts (not installed)
libbrightness.so                built plugin module
xfce4-brightness-ctl            built command-line helper
config.mk                       generated by ./configure (optional)
VERSION                         package version used by distro builds
build-deb.sh                    build a .deb locally into dist/
distro/debian/build.sh          build a .deb
distro/fedora/build.sh          build a Fedora .rpm
distro/suse/build.sh            build an openSUSE .rpm
.github/workflows/              CI packaging workflows
```

## Dependencies

Build dependencies (Debian/Ubuntu package names):

- `gcc`
- `pkg-config`
- `libxfce4panel-2.0-dev`
- `libgtk-3-dev`
- `libxfce4util-dev`
- `libx11-dev`
- `libxrandr-dev`
- `libgdk-pixbuf-2.0-dev`
- `libglib2.0-dev` / `libglib2.0-bin` (for `glib-compile-resources`)

Runtime dependencies:

- Xfce4 panel (`libxfce4panel-2.0`)
- `xrandr` (from `x11-xserver-utils`) for the X11 backend
- `wl-gammactl` for the Wayland backend on wlroots compositors (optional)
- An SVG-capable GdkPixbuf loader at build time (usually `librsvg2-common`)

The plugin uses libXrandr directly to enumerate monitors. This avoids spawning
`xrandr --listmonitors` when the popup opens, which is dramatically faster
(about 0.02 ms instead of about 160 ms).

## Build and install

```sh
make
sudo make install
xfce4-panel -r
```

The default prefix is `/usr`, which matches the directory the Xfce panel scans
for external plugins. To install elsewhere, configure with a different prefix
first:

```sh
./configure --prefix=/usr/local
make
sudo make install
```

`./configure` accepts `--prefix=PATH` and `--libdir=PATH` and writes
`config.mk`, which the Makefile includes. You can also override the variables
directly, for example `sudo make install PREFIX=/usr/local`.

Then add the applet from the panel's **Add New Items** dialog as
**Brightness**.

Default install locations:

- `libbrightness.so` -> `<libdir>/xfce4/panel/plugins/`
- `brightness.desktop` -> `<prefix>/share/xfce4/panel/plugins/`
- `xfce4-brightness-ctl` -> `<prefix>/bin/`

With the default prefix `/usr`, libdir is taken from
`pkg-config --variable=libdir libxfce4panel-2.0`, so it matches the panel's own
location on each distribution:

```
Debian/Ubuntu: /usr/lib/x86_64-linux-gnu/xfce4/panel/plugins/libbrightness.so
Fedora/openSUSE: /usr/lib64/xfce4/panel/plugins/libbrightness.so
Arch: /usr/lib/xfce4/panel/plugins/libbrightness.so

/usr/share/xfce4/panel/plugins/brightness.desktop
/usr/bin/xfce4-brightness-ctl
```

When a custom prefix is used, libdir defaults to `<prefix>/lib` and can be
overridden with `--libdir` or `LIBDIR=`.

### Distribution file conflicts

No conflicting package files were found for the names this project installs:

- `/usr/share/xfce4/panel/plugins/brightness.desktop`
- `libbrightness.so` in the distribution's Xfce panel plugin directory
- `/usr/bin/xfce4-brightness-ctl`

Notes from checking Debian, Ubuntu, Fedora, openSUSE and Arch repositories:

- `brightnessctl` provides `/usr/bin/brightnessctl` and does not conflict.
- Fedora's `deepin-tray-loader` also ships a `libbrightness.so`, but in
  `/usr/lib/dde-dock/plugins/`, not in the Xfce panel plugin directory.
- No package named `xfce4-brightness-plugin`, `xfce4-brightness-ctl` or
  equivalent was found in the official repositories or the Arch AUR.

Distro-specific libdirs such as Fedora/openSUSE `/usr/lib64` and Arch `/usr/lib`
are handled by the pkg-config-derived libdir above.

Uninstall:

```sh
sudo make uninstall
xfce4-panel -r
```

Clean generated files:

```sh
make clean
```

## Distribution packages

Package build scripts and GitHub Actions workflows are included:

- Debian: `distro/debian/build.sh` produces a `.deb` using `dpkg-deb`.
  Run `./build-deb.sh` to build locally; the package is written to `dist/`
  (or to an optional output directory argument).
- Fedora: `distro/fedora/build.sh` generates a spec and builds with `rpmbuild`.
- openSUSE: `distro/suse/build.sh` generates a spec and builds with `rpmbuild`.

Workflows run on pushes to `main`, `next`, `build-package` and on manual
dispatch:

- `.github/workflows/debian.yml`
- `.github/workflows/fedora.yml`
- `.github/workflows/suse.yml`

Each uploads its package as a workflow artifact. The package version comes from
the `VERSION` file.

## Notes on monitor synchronisation

- Monitors are discovered through XRandR (`XRRGetMonitors`), with a fallback to
  parsing `xrandr` output if the fast path is unavailable.
- GDK `monitor-added` and `monitor-removed` signals trigger a refresh.
- Once per second the plugin compares the monitor gamma against the stored
  brightness and restores it if the X server reset it (for example after
  wake-up, login or a mode change). On X11 the gamma ramp is written in-process
  through XRandR, so this check is cheap and does not spawn `xrandr` each time.
- On Wayland the same check keeps a working `wl-gammactl` instance alive for the
  stored brightness, restarting it if it disappeared.
- Because state is shared, two applets applying the same values cannot cause
  brightness to oscillate.

## Troubleshooting

### The applet is not listed in "Add New Items"

Verify both files exist:

```sh
ls /usr/share/xfce4/panel/plugins/brightness.desktop
ls /usr/lib/x86_64-linux-gnu/xfce4/panel/plugins/libbrightness.so
```

If the desktop file is missing, reinstall with `sudo make install` and restart
the panel:

```sh
xfce4-panel -r
```

### Brightness changes do nothing

Check that `xrandr` works and the monitor name is valid:

```sh
xrandr --listmonitors
xrandr --output DP-1 --brightness 0.80
```

### Two applets still flicker

Make sure both applets are running the current build, remove the shared state
file, and restart the panel:

```sh
rm ~/.config/xfce4/brightness-applet/state.rc
xfce4-panel -r
```

### Opening the popup is slow

The current version uses libXrandr instead of spawning `xrandr`, so opening the
popup should be immediate. If it is slow, the panel is likely still loading an
old `libbrightness.so`; reinstall and restart the panel.

### Icons are blank

The icons are embedded in the plugin binary and generated at build time. Rebuild
the plugin to regenerate them:

```sh
make clean
make
sudo make install
xfce4-panel -r
```
