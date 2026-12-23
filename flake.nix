{
  description = "Trigger 6 USB display driver";
  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = { self, nixpkgs }:
    let
      eachSystem = nixpkgs.lib.genAttrs [ "x86_64-linux" "aarch64-linux" ];
    in {
      nixosModules.default = import ./module.nix;
      packages = eachSystem (system:
        let pkgs = nixpkgs.legacyPackages.${system};
        in {
          default = pkgs.callPackage ./package.nix { inherit (pkgs.linuxPackages) kernel; };
        });
      devShells = eachSystem (system:
        let pkgs = nixpkgs.legacyPackages.${system};
        in {
          default = pkgs.mkShell {
            inputsFrom = [ self.packages.${system}.default ];
            KSRC = "${pkgs.linux.dev}/lib/modules/${pkgs.linux.modDirVersion}/build";
          };
        });
      checks = eachSystem (system:
        let
          pkgs = nixpkgs.legacyPackages.${system};
          host = nixpkgs.lib.nixosSystem {
            inherit system;
            modules = [
              self.nixosModules.default
              { hardware.trigger6.enable = true; system.stateVersion = "26.05"; }
            ];
          };
        in {
          trigger6 = self.packages.${system}.default;
          nixos =
            assert nixpkgs.lib.hasInfix "options trigger6 workers=4 partial=0"
              host.config.boot.extraModprobeConfig;
            nixpkgs.lib.findFirst (pkg: (pkg.pname or "") == "trigger6")
              (throw "Missing trigger6 kernel module") host.config.boot.extraModulePackages;
          power = pkgs.runCommand "trigger6-power-test" { } ''
            cp ${./tools/power.py} power.py
            PYTHONPATH=. ${pkgs.python3}/bin/python3 ${./tests/test_power.py}
            touch "$out"
          '';
          capture = pkgs.runCommand "trigger6-capture" { } ''
            ${pkgs.python3}/bin/python3 ${./tools/inspect_capture.py} \
              ${./captures/mctt6.pcapng} --decoder ${pkgs.libjpeg_turbo.bin}/bin/djpeg > "$out"
            grep -q '^full=53 partial=6 ' "$out"
          '';
          layout = pkgs.runCommandCC "trigger6-layout" { } ''
            cp ${./trigger6_layout.h} trigger6_layout.h
            cc -O2 -Wall -Wextra -Werror -UNDEBUG ${./tests/layout.c} -I. -o check
            ./check
            touch "$out"
          '';
        });
    };
}
