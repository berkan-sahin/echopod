{
  description = "Development environment for EchoPod";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";
  inputs.flake-utils.url = "github:numtide/flake-utils";

  outputs = { self, nixpkgs, flake-utils }:
    flake-utils.lib.eachDefaultSystem (system:
      let
        pkgs = nixpkgs.legacyPackages.${system};

        # tools/requirements.txt and tools/requirements-build.txt
        python = pkgs.python3.withPackages (ps: with ps; [
          pillow
          fonttools
          mutagen
          pyinstaller
        ]);
      in
      {
        devShells.default = pkgs.mkShell {
          # The wasm32 freestanding build (cmake --preset web) breaks under
          # the wrapper's hardening flags.
          hardeningDisable = [ "all" ];

          packages = with pkgs; [
            # Host simulator, tests
            cmake
            ninja
            pkg-config
            # clang-format, checked by ctest. Its output changes between releases:
            # 23 is the one the tree is formatted with (MSYS2 has 23 too).
            llvmPackages_23.clang-tools
            SDL2
            clang # the tree is warning-clean under clang, not gcc

            # Device firmware (cmake --preset device / release / neo)
            # arm-none-eabi-gcc with newlib. 13.x: the release image links with
            # 12.3 to 14.3, and not with 15.
            gcc-arm-embedded-13

            # Theme editor preview (cmake --preset web) and its site
            # Unwrapped: cmake/wasm32.cmake runs plain `clang --target=wasm32`,
            # and the nixpkgs cc-wrapper adds native-only flags to it.
            llvmPackages.clang-unwrapped
            lld
            llvm
            nodejs_22

            # Tools, echo-sync
            python

            # external/rkdeveloptool (docs/device-install.md fallback)
            autoconf
            automake
            libtool
            libusb1
          ];

          shellHook = ''
            export CC=${pkgs.clang}/bin/clang
            # cmake/wasm32.cmake looks up plain `clang`: find the unwrapped one first.
            export PATH=${pkgs.llvmPackages.clang-unwrapped}/bin:$PATH
            # ...which has a clang-format of its own: keep the pinned one ahead of it.
            export PATH=${pkgs.llvmPackages_23.clang-tools}/bin:$PATH
            export CMAKE_GENERATOR=Ninja
          '';
        };
      });
}
