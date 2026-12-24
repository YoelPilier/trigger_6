{ config, lib, pkgs, ... }:
let
  cfg = config.hardware.trigger6;
in {
  options.hardware.trigger6 = {
    enable = lib.mkEnableOption "Trigger 6 USB display support";
    partial = lib.mkEnableOption "experimental Trigger 6 partial row writes";
    hardwareCursor = lib.mkOption {
      type = lib.types.bool;
      default = true;
      description = "Expose the 64x64 hardware cursor plane to the compositor.";
    };
    skipUnchanged = lib.mkOption {
      type = lib.types.bool;
      default = true;
      description = "Skip USB submissions for small updates with identical BGR24 pixels.";
    };
    workers = lib.mkOption {
      type = lib.types.ints.between 1 4;
      default = 4;
      description = "Maximum number of conversion threads, including the DRM caller.";
    };
  };

  config = lib.mkIf cfg.enable {
    boot.extraModulePackages = [
      (pkgs.callPackage ./package.nix {
        inherit (config.boot.kernelPackages) kernel;
        inherit (cfg) hardwareCursor;
      })
    ];
    boot.extraModprobeConfig = ''
      options trigger6 workers=${toString cfg.workers} partial=${if cfg.partial then "1" else "0"} skip_unchanged=${if cfg.skipUnchanged then "1" else "0"}
    '';
  };
}
