{ lib, kernel }:
kernel.stdenv.mkDerivation {
  pname = "trigger6";
  version = "0.2.7";
  src = lib.fileset.toSource {
    root = ./.;
    fileset = lib.fileset.unions [
      ./Makefile ./trigger6.h ./trigger6_layout.h ./trigger6_commands.c ./trigger6_connector.c
      ./trigger6_drv.c ./trigger6_transfer.c
    ];
  };
  dontPatchELF = true;
  enableParallelBuilding = true;
  nativeBuildInputs = kernel.moduleBuildDependencies;
  makeFlags = [ "KSRC=${kernel.dev}/lib/modules/${kernel.modDirVersion}/build" ];
  installPhase = ''
    install -Dm644 trigger6.ko "$out/lib/modules/${kernel.modDirVersion}/extra/trigger6.ko"
  '';
  meta.license = lib.licenses.gpl2Only;
}
