{
  description = "BLUFF-WM scrolling tiling Wayland compositor";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-24.11";

  outputs = { self, nixpkgs }:
    let
      systems = [ "x86_64-linux" "aarch64-linux" ];
      forAllSystems = nixpkgs.lib.genAttrs systems;
    in {
      packages = forAllSystems (system:
        let
          pkgs = import nixpkgs { inherit system; };
        in {
          default = pkgs.stdenv.mkDerivation {
            pname = "bluff-wm";
            version = "0.1.0";
            src = self;
            nativeBuildInputs = [ pkgs.zig pkgs.pkg-config pkgs.wayland-scanner ];
            buildInputs = [
              pkgs.wlroots_0_17
              pkgs.wayland
              pkgs.libxkbcommon
              pkgs.libinput
              pkgs.freetype
              pkgs.fontconfig
              pkgs.dejavu_fonts
              pkgs.xkeyboard_config
              pkgs.xwayland
              pkgs.rofi
              pkgs.dbus
              pkgs.firefox
              pkgs.mousepad
              pkgs.thunar
              pkgs.alacritty
            ];
            dontConfigure = true;
            buildPhase = "zig build -Doptimize=ReleaseSafe";
            installPhase = ''
              mkdir -p $out/bin $out/share/wayland-sessions
              install -Dm755 zig-out/bin/bluff-wm $out/bin/bluff-wm
              install -Dm644 blfs/desktop/bluff-wm.desktop $out/share/wayland-sessions/bluff-wm.desktop
            '';
          };
        });

      devShells = forAllSystems (system:
        let pkgs = import nixpkgs { inherit system; };
        in {
          default = pkgs.mkShell {
            nativeBuildInputs = [ pkgs.zig pkgs.pkg-config pkgs.wayland-scanner ];
            buildInputs = [
              pkgs.wlroots_0_17
              pkgs.wayland
              pkgs.libxkbcommon
              pkgs.libinput
              pkgs.freetype
              pkgs.fontconfig
              pkgs.dejavu_fonts
              pkgs.xkeyboard_config
              pkgs.xwayland
              pkgs.rofi
              pkgs.dbus
              pkgs.firefox
              pkgs.mousepad
              pkgs.thunar
              pkgs.alacritty
            ];
          };
        });

      apps = forAllSystems (system: {
        default = {
          type = "app";
          program = "${self.packages.${system}.default}/bin/bluff-wm";
        };
      });
    };
}
