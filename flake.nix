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
          jpeg-test = pkgs.runCommand "trigger6-jpeg-test" {
            nativeBuildInputs = [ pkgs.python3 pkgs.libjpeg_turbo.bin ];
          } ''
            mkdir -p "$out"
            cp ${./tools/jpeg_trial.py} "$out/jpeg_trial.py"
            python3 -I "$out/jpeg_trial.py" --ppm | cjpeg -quality 85 -sample 2x2 -baseline > "$out/bars.jpg"
            djpeg "$out/bars.jpg" > "$out/decoded.ppm"
            python3 -I "$out/jpeg_trial.py"
            cp ${./tools/inspect_capture.py} inspect_capture.py
            PYTHONPATH=. python3 ${./tests/jpeg_trial.py} "$out" ${self.packages.${system}.stream}/bin/trigger6-stream
            python3 -I "$out/jpeg_trial.py" --header > "$out/trigger6_bars.h"
            rm "$out/decoded.ppm"
          '';
          stream = pkgs.runCommandCC "trigger6-stream" {
            buildInputs = [ pkgs.libjpeg_turbo ];
          } ''
            mkdir -p "$out/bin"
            cc -O2 -Wall -Wextra -Werror ${./tools/stream.c} -lturbojpeg -o "$out/bin/trigger6-stream"
            "$out/bin/trigger6-stream"
          '';
          jpeg-steps = pkgs.runCommand "trigger6-jpeg-steps" {
            nativeBuildInputs = [ pkgs.python3 pkgs.libjpeg_turbo.bin ];
          } ''
            mkdir -p "$out"
            cp ${self.packages.${system}.jpeg-test}/trigger6_bars.h "$out/"
            cp ${./tools/inspect_capture.py} inspect_capture.py
            cp ${./tools/jpeg_trial.py} jpeg_trial.py
            PYTHONPATH=. python3 ${./tools/jpeg_steps.py} \
              ${self.packages.${system}.jpeg-test}/bars.jpg \
              ${self.packages.${system}.stream}/bin/trigger6-stream > "$out/trigger6_steps_data.h"
          '';
          vulkan = import ./vulkan.nix { inherit pkgs; };
          vk-module = pkgs.callPackage ./package.nix {
            inherit (pkgs.linuxPackages) kernel;
            jpegFixture = self.packages.${system}.jpeg-test;
            nv12 = true;
            vk = true;
          };
          nv12-module = pkgs.callPackage ./package.nix {
            inherit (pkgs.linuxPackages) kernel;
            jpegFixture = self.packages.${system}.jpeg-test;
            nv12 = true;
          };
          rgb32-module = pkgs.callPackage ./package.nix {
            inherit (pkgs.linuxPackages) kernel;
            rgb32 = true;
          };
          cursor-module = pkgs.callPackage ./package.nix {
            inherit (pkgs.linuxPackages) kernel;
            cursor = true;
          };
          steps-module = pkgs.callPackage ./package.nix {
            inherit (pkgs.linuxPackages) kernel;
            jpegFixture = self.packages.${system}.jpeg-steps;
            steps = true;
          };
          stream-module = pkgs.callPackage ./package.nix {
            inherit (pkgs.linuxPackages) kernel;
            jpegFixture = self.packages.${system}.jpeg-test;
            stream = true;
          };
          jpeg-module = pkgs.callPackage ./package.nix {
            inherit (pkgs.linuxPackages) kernel;
            jpegFixture = self.packages.${system}.jpeg-test;
          };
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
          accelerated = host.extendModules {
            modules = [ { hardware.trigger6.vulkan.enable = true; } ];
          };
          softwareHost = host.extendModules {
            modules = [{
              hardware.trigger6 = {
                hardwareCursor = false;
                skipUnchanged = false;
                workers = 2;
              };
            }];
          };
          moduleFor = machine: nixpkgs.lib.findFirst (pkg: (pkg.pname or "") == "trigger6")
            (throw "Missing trigger6 kernel module") machine.config.boot.extraModulePackages;
        in {
          inherit (self.packages.${system}) stream stream-module steps-module cursor-module rgb32-module nv12-module vulkan vk-module;
          jpeg-module = self.packages.${system}.jpeg-module;
          jpeg-test = self.packages.${system}.jpeg-test;
          trigger6 = self.packages.${system}.default;
          nixos =
            assert nixpkgs.lib.hasInfix "options trigger6 workers=4 partial=0 skip_unchanged=1"
              host.config.boot.extraModprobeConfig;
            assert (moduleFor host).drvPath == self.packages.${system}.default.drvPath;
            moduleFor host;
          nixos-vulkan =
            assert !(host.config.systemd.services ? trigger6-vulkan);
            assert accelerated.config.systemd.services.trigger6-vulkan.serviceConfig.User == "trigger6-vk";
            assert (moduleFor accelerated).version == "0.2.23";
            assert nixpkgs.lib.hasInfix "trigger6nv12" accelerated.config.services.udev.extraRules;
            moduleFor accelerated;
          nixos-software-cursor =
            assert nixpkgs.lib.hasInfix "options trigger6 workers=2 partial=0 skip_unchanged=0"
              softwareHost.config.boot.extraModprobeConfig;
            assert (moduleFor host).drvPath != (moduleFor softwareHost).drvPath;
            moduleFor softwareHost;
          stream-measure = pkgs.runCommand "trigger6-stream-measure-test" { } ''
            cp ${./tools/stream_measure.py} stream_measure.py
            cp ${./tools/vk_bridge.py} vk_bridge.py
            PYTHONPATH=. ${pkgs.python3}/bin/python3 ${./tests/test_stream_measure.py}
            touch "$out"
          '';
          power = pkgs.runCommand "trigger6-power-test" { } ''
            cp ${./tools/power.py} power.py
            PYTHONPATH=. ${pkgs.python3}/bin/python3 ${./tests/test_power.py}
            touch "$out"
          '';
          capture = pkgs.runCommand "trigger6-capture" { } ''
            cp ${./tools/cursor.py} cursor.py
            cp ${./tools/inspect_capture.py} inspect_capture.py
            PYTHONPATH=. ${pkgs.python3}/bin/python3 ${./tests/test_cursor.py} ${./captures/mctt6.pcapng}
            ${pkgs.python3}/bin/python3 ${./tools/inspect_capture.py} \
              ${./captures/mctt6.pcapng} --decoder ${pkgs.libjpeg_turbo.bin}/bin/djpeg > "$out"
            ${pkgs.python3}/bin/python3 ${./tools/inspect_capture.py} \
              ${./captures/mctt6.pcapng} --timeline >> "$out"
            grep -q 'DRI={1: 59} JPEG_interrupts=59/59' "$out"
            grep -q 'enabled=1 cmd=4 fmt=13 packets=53 .*reconstructed=53$' "$out"
            grep -q 'enabled=1 cmd=7 fmt=13 packets=6 .*reconstructed=6$' "$out"
            grep -q '^full=53 partial=6 .*fragments=131$' "$out"
          '';
          layout = pkgs.runCommandCC "trigger6-layout" { } ''
            cp ${./trigger6_layout.h} trigger6_layout.h
            cp ${./trigger6_nv12.h} trigger6_nv12.h
            cc -O2 -Wall -Wextra -Werror -UNDEBUG ${./tests/layout.c} -I. -o check
            ./check
            cc -O2 -Wall -Wextra -Werror -UNDEBUG -DTRIGGER6_VK ${./tests/layout.c} -I. -o check-stream
            ./check-stream
            touch "$out"
          '';
        });
    };
}
