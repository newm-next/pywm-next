{
  description = "pywm-next - core of newm-next";

  inputs = {
    nixpkgs.url = "github:nixos/nixpkgs/nixos-unstable";
    flake-utils.url = "github:numtide/flake-utils";
  };

  outputs = { self, nixpkgs, flake-utils }:
  flake-utils.lib.eachDefaultSystem (
    system:
    let
      pkgs = import nixpkgs {
        inherit system;
      };
      has_xwayland = true;
      inherit (pkgs.lib) optionals;
    in
    {
      packages.pywm-next = (
        pkgs.python3.pkgs.buildPythonPackage rec {
          pname = "pywm";
          version = "0.3.2";
          pyproject = true;
          build-system = [ pkgs.python3.pkgs.setuptools ];

          # BEGIN f**king subprojects bug workaround for 'src = ./.'
          srcs = [
            ./.
            (builtins.fetchGit {
              url = "https://gitlab.freedesktop.org/wlroots/wlroots.git";
              ref = "refs/tags/0.20.3";
              rev = "4748d7d6088bf598e8f0858f128b9d2c99f3f6e0";
            })
          ];

          setSourceRoot = ''
            for i in ./*; do
              if [ -f "$i/wlroots.syms" ]; then
                wlrootsDir=$i
              fi
              if [ -f "$i/pywm/pywm.py" ]; then
                sourceRoot=$i
              fi
            done
          '';

          preConfigure = ''
            echo "--- Pre-configure --------------"
            echo "  wlrootsDir=$wlrootsDir"
            echo "  sourceRoot=$sourceRoot"
            echo "--- ls -------------------------"
            ls -al
            echo "--- ls ../wlrootsDir -----------"
            ls -al ../$wlrootsDir

            rm -rf ./subprojects/wlroots 2> /dev/null
            cp -r ../$wlrootsDir ./subprojects/wlroots
            rm -rf ./build

            echo "--- ls ./subprojects/wlroots ---"
            ls -al ./subprojects/wlroots/
            echo "--------------------------------"
          '';
          # END F**king subprojects bug workaround

          mesonFlags = if has_xwayland then [ "-Dxwayland=enabled" ] else [];

          nativeBuildInputs = with pkgs; [
            meson
            ninja
            pkg-config
            wayland-scanner
            glslang
          ];

          preBuild = "cd ..";

          buildInputs = with pkgs; [
            libGL
            wayland
            wayland-scanner
            wayland-protocols
            libinput
            libxkbcommon
            pixman
            libdrm
            libgbm
            hwdata
            libdisplay-info
            libliftoff
            lcms2
            vulkan-loader
            mesa
            seatd

            libpng
            ffmpeg
            libcap

            xorg.xcbutilwm
            xorg.xcbutilrenderutil
            xorg.xcbutilerrors
            xorg.xcbutilimage
            xorg.libX11
          ] ++ optionals has_xwayland [
            xwayland
          ];

          propagatedBuildInputs = with pkgs.python3Packages; [
            imageio
            numpy
            pycairo
            evdev
          ];
        }
      );

      devShell = let
        my-python = pkgs.python3;
        python-with-my-packages = my-python.withPackages (ps: with ps; [
          imageio
          numpy
          pycairo
          evdev
          matplotlib

          python-lsp-server
          (pylsp-mypy.overrideAttrs (old: { pytestCheckPhase = "true"; }))
          mypy
        ]);
      in
        pkgs.mkShell {
          nativeBuildInputs = with pkgs; [ 
            meson
            ninja
            pkg-config
            wayland-scanner
            glslang
          ];

          buildInputs = with pkgs; [ 
            libGL
            wayland
            wayland-scanner
            wayland-protocols
            libinput
            libxkbcommon
            pixman
            libdrm
            libgbm
            hwdata
            libdisplay-info
            libliftoff
            lcms2
            seatd
            vulkan-loader
            mesa

            libpng
            ffmpeg
            libcap
            python-with-my-packages 

            xorg.xcbutilwm
            xorg.xcbutilrenderutil
            xorg.xcbutilerrors
            xorg.xcbutilimage
            xorg.libX11
            xwayland
          ];

        };
    }
  );
}
