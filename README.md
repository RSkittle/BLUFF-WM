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

BLUFF-WM uses Zig 0.14 or newer and wlroots 0.17 for Linux development.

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
zig build run -- --check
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

### License
 GNU GENERAL PUBLIC LICENSE Version 2