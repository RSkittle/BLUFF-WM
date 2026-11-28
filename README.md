# BLUFF-WM
Bluff WM is a Scrolling Tiling Wayland window manager like Niri &amp; Umbriel

## Design Choices
Written in Zig using ZON (Zig Object Notation) as a configuration language

BLUFF is directly inspired by Niri, with the inspiration to make it more modular and efficient

## Modularity
You can use the compiler flags to disable option features like:
- XWayland
- Animations
- Blur
- Transparency


## Efficiency
BLUFF in it's default state (No stripped features) will use an average of ~32MiB of RAM

## Portal
`xdg-desktop-portal-wlr` paired with `xdg-desktop-portal-gtk`

The portal selection is modular and modifyable in ```~/.config/bluff/portal.zon```

### Default applications:
- File Manager: Thunar
- Browser: Zen-Browser
- Terminal: Alacritty
- Editor: Emacs

Configured in ```~/.config/bluff/apc.zon```

## Configuration
Configuration is handled in a very easy to use Zig-Object-Notation
### Config locations
- Main: ```~/.config/bluff/cfg.zon```
- Default Apps: ```~/.config/bluff/apc.zon```
- Desktop Portal(s): ```~/.config/bluff/portal.zon```


## Project
Started by UnknownSkittle, simply because Niri was a good concept, but it was missing something

## Building

BLUFF-WM supports Zig 0.14, 0.15, and 0.16. The default source build and Nix flake use wlroots 0.17; Arch packages use wlroots 0.20.

```sh
zig build
sudo apt-get install libwlroots-dev libwayland-dev libxkbcommon-dev wayland-protocols
```

Run:

```sh
zig build run
```

Check the executable and feature configuration without starting a Wayland backend:

```sh
zig build run -Dcheck=true
```

## Features

Build flags can disable optional functionality:

```sh
zig build -Dxwayland=false
zig build -Danimations=false
zig build -Dblur=false
zig build -Dtransparency=false
```

XWayland support is currently tracked as a build feature. Runtime XWayland integration is not yet active.

## Configuration

BLUFF-WM reads ZON files from `~/.config/bluff/`:

- `cfg.zon` - compositor settings
- `apc.zon` - default applications
- `portal.zon` - desktop portal preference

Example files are included in `examples/`. Missing files fall back to the README defaults.

## Tests

```sh
zig build test
```

## Installation

### Recommended curl installer

Downloads the HTTPS repository, uses the pinned Zig 0.14.1 release when necessary, creates a ReleaseSafe build, and installs the binary and desktop session entry:

```sh
curl -fL https://raw.githubusercontent.com/RSkittle/BLUFF-WM/main/install.sh -o /tmp/install-bluff-wm.sh
sh /tmp/install-bluff-wm.sh
```

Set `PREFIX=$HOME/.local` to install without system privileges:

```sh
PREFIX=$HOME/.local sh /tmp/install-bluff-wm.sh
```

### Arch Linux

Build and install from the included `PKGBUILD`:

```sh
mkdir -p build/bluff-wm
cp PKGBUILD build/bluff-wm/
cd build/bluff-wm
makepkg -si
```

An AUR package is also suitable for publishing this `PKGBUILD`.

### Nix

Run directly:

```sh
nix run github:RSkittle/BLUFF-WM
```

Or enter the development shell:

```sh
nix develop
zig build
```

## Keybindings

- `Alt+Enter` or `Alt+T`: launch Alacritty
- `Alt+B`: launch Zen Browser
- `Alt+F`: launch Thunar
- `Alt+E`: launch Emacs
- `Alt+Left` / `Alt+Right`: focus adjacent tiled window
- `Alt+Shift+Left` / `Alt+Shift+Right`: reorder the focused window
- `Alt+1` through `Alt+9`: switch workspace
- `Alt+Q`: close the focused window
- `Alt+Shift+Q`: terminate BLUFF-WM

## Runtime memory

The default feature set targets approximately 32 MiB RSS. Feature build flags and debug builds can increase memory use. For a release build:

```sh
zig build -Doptimize=ReleaseSafe
zig build -Doptimize=ReleaseSafe -Dxwayland=false -Danimations=false -Dblur=false -Dtransparency=false
```

### License
 GNU GENERAL PUBLIC LICENSE Version 2