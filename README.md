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
- Browser: Firefox (Zen-Browser remains optional; nested Wayland startup is unstable)
- Terminal: Alacritty
- Editor: Mousepad (Emacs is available as an optional terminal/X11 editor)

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
./install.sh
```

Run the installer from a checkout to install the native build/runtime dependencies and build that checkout, including local changes. On Arch Linux, the installer uses `yay` or `paru` (or builds the AUR package directly) to provide `wlroots0.20` when needed. Alternatively, `makepkg -si` from the checkout builds local sources and installs the declared rofi/XWayland dependencies, provided `wlroots0.20` is already installed.

Run:

```sh
zig build run
```

### Try it inside your existing desktop

When launched from a Wayland or X11 session, BLUFF-WM automatically selects that nested backend unless `WLR_BACKENDS` is explicitly set. From a terminal in your existing session:

```sh
bluff-wm
```

To select a backend explicitly, use:

```sh
WLR_BACKENDS=wayland bluff-wm
WLR_BACKENDS=x11 zig-out/bin/bluff-wm
```

This opens BLUFF-WM as a window in the current compositor, so you can test it without replacing your desktop session or taking over a TTY. Nested backends automatically use Alt as `MOD`, leave XWayland disabled to avoid host X socket conflicts, and route launched apps to the nested Wayland display. Rofi must have its Wayland backend enabled for nested use. Press Escape to dismiss the startup cheatsheet; other shortcuts remain active while it is open. Set `BLUFF_TEST_MODE=0` to keep the configured modifier in a nested run. If starting a nested build with `zig build run`, build first with `zig build`, then run the installed binary as above.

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

- `MOD+O`: open the window overview; use the arrow keys or Tab to select, Enter to focus, and Escape or `MOD+O` to exit
- `MOD+F1`: show the in-WM keybind cheatsheet; Escape closes it
- `MOD+Space`: open the application launcher (`rofi -show drun` by default)
- `MOD+E`: Thunar
- `MOD+F`: Thunar (alternate)
- `MOD+T` or `MOD+Enter`: Alacritty
- `MOD+B`: Firefox in nested sessions; configured browser in direct sessions
- `MOD+Space`: `rofi -show drun`
- `MOD+Shift+E`: Emacs
- `MOD+Left` / `MOD+Right`: focus adjacent window
- `MOD+Tab`: focus the next tiled window
- `MOD+Shift+Left` / `MOD+Shift+Right`: reorder the focused window
- `MOD+Equals` / `MOD+Minus`: widen or narrow the focused window
- `MOD+Shift+Equals` / `MOD+Shift+Minus`: make the focused window taller or shorter
- `MOD+1` through `MOD+9`: switch workspace
- `MOD+Q`: close the focused window
- `MOD+Shift+Q`: quit BLUFF-WM

When running directly on a TTY, `Ctrl+Alt+F1` through `Ctrl+Alt+F12` requests a VT switch through wlroots' active session.
BLUFF-WM supports the layer-shell protocol used by panels and Wayland launchers such as Rofi.

Example files are included in `examples/`. Missing files fall back to the README defaults.

The keybindings are configured in `cfg.zon` under `.binds`; the shipped example lists every default binding. `MOD` in a binding follows `.mod_key` (`"Super"`, `"Alt"`, or `"Ctrl"`). When nested with `WLR_BACKENDS=wayland` or `x11`, `MOD` automatically becomes Alt for easier testing. Set `.focus_follows_pointer` and the outer/inner gaps in the same file to adjust pointer focus and spacing.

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