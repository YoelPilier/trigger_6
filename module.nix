{ config, lib, pkgs, ... }:
let
  cfg = config.hardware.trigger6;
in {
  options.hardware.trigger6 = {
    enable = lib.mkEnableOption "Trigger 6 USB display support";
    partial = lib.mkEnableOption "experimental Trigger 6 partial row writes";
    workers = lib.mkOption {
      type = lib.types.ints.between 1 4;
      default = 4;
      description = "Maximum number of conversion threads, including the DRM caller.";
    };
  };

  config = lib.mkIf cfg.enable {
    boot.extraModulePackages = [
      (pkgs.callPackage ./package.nix { inherit (config.boot.kernelPackages) kernel; })
    ];
    boot.extraModprobeConfig = ''
      options trigger6 workers=${toString cfg.workers} partial=${if cfg.partial then "1" else "0"}
    '';
  };
}
