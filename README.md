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

Configured in `${XDG_CONFIG_HOME:-~/.config}/bluff/apc.zon`.

## Configuration
Configuration is handled in a very easy to use Zig-Object-Notation
### Config locations
- Main: `${XDG_CONFIG_HOME:-~/.config}/bluff/cfg.zon`
- Default Apps: `${XDG_CONFIG_HOME:-~/.config}/bluff/apc.zon`
- Desktop Portal(s): `${XDG_CONFIG_HOME:-~/.config}/bluff/portal.zon`


## Project
Started by UnknownSkittle, simply because Niri was a good concept, but it was missing something

## Building

BLUFF-WM supports Zig 0.14 through 0.17. The default source build and Nix flake use wlroots 0.17; Arch packages use wlroots 0.20.

```sh
zig build
sudo apt-get install libwlroots-dev libwayland-dev libxkbcommon-dev wayland-protocols
```

Run:

```sh
zig build run
```

### Try it inside your existing desktop

The wlroots backend can run nested inside Wayland or X11. From a terminal in your existing session:

```sh
WLR_BACKENDS=wayland zig-out/bin/bluff-wm
```

For an X11 desktop use:

```sh
WLR_BACKENDS=x11 zig-out/bin/bluff-wm
```

This opens BLUFF-WM as a window in the current compositor, so you can test it without replacing your desktop session or taking over a TTY. If starting a nested build with `zig build run`, build first with `zig build`, then run the installed binary as above.

On a direct TTY session, use `Ctrl+Alt+F2` through `Ctrl+Alt+F6` to switch virtual terminals. This requires starting BLUFF-WM as a logind/libseat-managed session; a nested compositor intentionally cannot switch the host TTY.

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

## Configuration

On first start BLUFF-WM creates `cfg.zon`, `apc.zon`, and `portal.zon` in `${XDG_CONFIG_HOME:-~/.config}/bluff/`. Existing files are never overwritten.

- `cfg.zon` - compositor settings
- `apc.zon` - default applications and launcher
- `portal.zon` - desktop portal preference

The default keybindings are:

- `Super+O`: open the window overview; use the arrow keys or Tab to select, Enter to focus, and Escape or `Super+O` to exit
- `Super+F1`: show the in-WM keybind cheatsheet; Escape closes it
- `Super+E`: Thunar
- `Super+F`: Thunar (alternate)
- `Super+T` or `Super+Enter`: Alacritty
- `Super+B`: Zen Browser
- `Super+Space`: `rofi -show drun`
- `Super+Shift+E`: Emacs
- `Super+Left` / `Super+Right`: focus adjacent window
- `Super+Tab`: focus the next tiled window
- `Super+Shift+Left` / `Super+Shift+Right`: reorder the focused window
- `Super+Equals` / `Super+Minus`: widen or narrow the focused window
- `Super+Shift+Equals` / `Super+Shift+Minus`: make the focused window taller or shorter
- `Super+1` through `Super+9`: switch workspace
- `Super+Q`: close the focused window
- `Super+Shift+Q`: quit BLUFF-WM

When running directly on a TTY, `Ctrl+Alt+F1` through `Ctrl+Alt+F12` requests a VT switch through wlroots' active session.

Example files are included in `examples/`. Missing files fall back to the README defaults.

The keybindings are configured in `cfg.zon` under `.binds`; the shipped example lists every default binding. `Super` in a binding follows `.mod_key` (which can also be set to `Alt` or `Ctrl`). Set `.focus_follows_pointer` and the outer/inner gaps in the same file to adjust pointer focus and spacing.

The keybind cheatsheet is shown at startup by default. Set `.show_cheatsheet_on_startup = false` to disable it. Run programs when the compositor starts by listing shell commands in `.autostart`, for example `.autostart = .{ "waybar", "nm-applet" }`. The commands are started after the Wayland display is ready and run asynchronously.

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

## Runtime memory

The default feature set targets approximately 32 MiB RSS. Feature build flags and debug builds can increase memory use. For a release build:

```sh
zig build -Doptimize=ReleaseSafe
zig build -Doptimize=ReleaseSafe -Dxwayland=false -Danimations=false -Dblur=false -Dtransparency=false
```

### License
 GNU GENERAL PUBLIC LICENSE Version 2