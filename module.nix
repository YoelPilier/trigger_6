{ config, lib, pkgs, ... }:
let
  cfg = config.hardware.trigger6;
  gpu = import ./vulkan.nix { inherit pkgs; };
in {
  options.hardware.trigger6 = {
    enable = lib.mkEnableOption "Trigger 6 USB display support";
    vulkan = {
      enable = lib.mkEnableOption "experimental adaptive NV12 via a local Vulkan service";
      maxFps = lib.mkOption {
        type = lib.types.enum [ 30 60 ];
        default = 60;
        description = "Maximum NV12 submissions per second at 1920x1080.";
      };
    };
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
    assertions = [{
      assertion = !(cfg.vulkan.enable && cfg.partial);
      message = "hardware.trigger6.vulkan requires hardware.trigger6.partial = false.";
    }];
    hardware.graphics.enable = lib.mkIf cfg.vulkan.enable true;
    users.groups.trigger6-vk = lib.mkIf cfg.vulkan.enable {};
    users.users.trigger6-vk = lib.mkIf cfg.vulkan.enable {
      isSystemUser = true;
      group = "trigger6-vk";
      extraGroups = [ "render" ];
    };
    services.udev.extraRules = lib.mkIf cfg.vulkan.enable ''
      SUBSYSTEM=="misc", KERNEL=="trigger6nv12", OWNER="trigger6-vk", MODE="0600", TAG+="systemd", ENV{SYSTEMD_WANTS}+="trigger6-vulkan.service"
    '';
    systemd.services.trigger6-vulkan = lib.mkIf cfg.vulkan.enable {
      description = "Trigger 6 adaptive NV12 display";
      bindsTo = [ "dev-trigger6nv12.device" ];
      after = [ "dev-trigger6nv12.device" "systemd-udevd.service" ];
      environment.XDG_RUNTIME_DIR = "/run/trigger6-vk";
      serviceConfig = {
        ExecStart = "${gpu}/bin/trigger6-bridge --service ${toString cfg.vulkan.maxFps}";
        User = "trigger6-vk";
        Group = "trigger6-vk";
        RuntimeDirectory = "trigger6-vk";
        RuntimeDirectoryMode = "0700";
        NoNewPrivileges = true;
        CapabilityBoundingSet = "";
        ProtectSystem = "strict";
        ProtectHome = true;
        PrivateTmp = true;
        PrivateNetwork = true;
        RestrictAddressFamilies = [ "AF_UNIX" ];
        LimitCORE = 0;
        TimeoutStopSec = 5;
      };
    };
    boot.extraModulePackages = [
      (pkgs.callPackage ./package.nix {
        inherit (config.boot.kernelPackages) kernel;
        inherit (cfg) hardwareCursor;
        service = cfg.vulkan.enable;
      })
    ];
    boot.extraModprobeConfig = ''
      options trigger6 workers=${toString cfg.workers} partial=${if cfg.partial then "1" else "0"} skip_unchanged=${if cfg.skipUnchanged then "1" else "0"}
    '';
  };
}
