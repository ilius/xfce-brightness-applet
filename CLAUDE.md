# CLAUDE.md

Project instructions for AI agents working on this repository.

## Overview

`xfce4-brightness-applet` is an external Xfce4 panel plugin with:

- a per-monitor brightness popup (`src/brightness-plugin.c`),
- a CLI for keyboard shortcuts (`src/xfce4-brightness-ctl.c`),
- X11 support via XRandR gamma ramps (falling back to `xrandr`), and
- Wayland/wlroots support via a shared `wl-gammactl` process.

Brightness state is shared between all applet instances and the CLI.

## Build

```sh
make
```

Install (requires root; installs into the panel's system plugin directory):

```sh
sudo make install
xfce4-panel -r
```

Other common commands:

```sh
make clean
./configure --prefix=/usr    # optional, writes config.mk
sudo make install PREFIX=/usr
./build-deb.sh               # local .deb in dist/
```

The default prefix is `/usr`; libdir is derived from
`pkg-config --variable=libdir libxfce4panel-2.0`.

## Formatting

C code follows a Go-like style: tab indentation, opening braces on the same
line, no space before call parentheses. Use the checked-in `.clang-format`:

```sh
clang-format -i src/brightness-plugin.c src/xfce4-brightness-ctl.c tools/svg2png.c
```

Run this after editing C files.

## Code layout

- `src/brightness-plugin.c` - panel plugin, UI, monitor/brightness backends,
  config/state management.
- `src/xfce4-brightness-ctl.c` - standalone CLI using the same config/state.
- `tools/svg2png.c` - build-time SVG to PNG rasterizer.
- `icons/*.svg` - icon sources; PNGs are generated and embedded via GResource.
- `distro/<distro>/build.sh` - Debian/Fedora/openSUSE package builders.
- `.github/workflows/` - package build CI.
- `VERSION` - package version used by distro scripts.

## Runtime files

- Shared state: `~/.config/xfce4/brightness-applet/state.rc` (GKeyFile).
- User config: `~/.config/xfce4/brightness-applet/config.toml`.
- Wayland process state: `~/.config/xfce4/brightness-applet/wayland-gamma.pid`.

Do not create the config file or monitor sections during startup, polling or
popup opening. They are created only when a popup action button, `Reset all`,
`Open config`, or a CLI action is used (`ensure_config()` / `ensure_config_file()`).

## Backend notes

- X11: enumerate monitors with `XRRGetMonitors`. Apply brightness by writing the
  gamma ramp of the output's **active** CRTC (`output->crtc`) only. Iterating
  `output->crtcs` writes inactive/clone CRTCs and causes monitors to overwrite
  each other (the old flashing bug).
- Compare the existing gamma ramp before writing. Use the same truncation as
  xrandr (`(guint16)(v * 65535.0)`) so the periodic guard does not rewrite the
  ramp unnecessarily.
- Wayland: `wl-gammactl` applies to all outputs, so a single `Display` row is
  used. The client must stay alive; `wayland-gamma.pid` coordinates one shared
  process between applets and the CLI.
- A 1-second guard timer re-applies stored brightness so wake-up/login gamma
  resets are repaired.

## Config semantics

- Root keys: `min_brightness`, `max_brightness`, `small_increment`,
  `big_increment`.
- Monitor sections (`[DP-1]`) override `small_increment`, `big_increment` and
  `default_brightness`.
- Valid brightness values are 5..1000. Values outside are ignored with a
  warning dialog re-armed by config mtime changes.
- Wayland caps effective brightness at 100% because `wl-gammactl` saturates at 1.0.

## Packaging

- Debian: `bash distro/debian/build.sh OUT_DIR`
- Fedora: `bash distro/fedora/build.sh OUT_DIR`
- openSUSE: `bash distro/suse/build.sh OUT_DIR`

Each script builds natively with `dpkg-deb` or `rpmbuild`. Workflows upload
resulting packages as artifacts.

## Verification

There is no unit test suite. Before finishing changes:

```sh
make clean && make
./xfce4-brightness-ctl help
```

For packaging changes, at minimum run `./build-deb.sh` locally. RPM scripts can
only be fully tested in their distro containers/workflows.

Do not commit generated binaries (`libbrightness.so`, `xfce4-brightness-ctl`,
`build/` outputs) or `config.mk`.
