{ lib, kernel, jpegFixture ? null, stream ? false, steps ? false, cursor ? false, rgb32 ? false, hardwareCursor ? true }:
let
  trial = jpegFixture != null;
  name = if rgb32 then "trigger6_rgb32" else if cursor then "trigger6_cursor" else if steps then "trigger6_steps" else if stream then "trigger6_plane30" else if trial then "trigger6_jpeg" else "trigger6";
in
kernel.stdenv.mkDerivation {
  pname = name;
  version = if rgb32 then "0.2.14" else if cursor then "0.2.13" else if steps then "0.2.10" else if stream then "0.2.12" else if trial then "0.2.8" else "0.2.15";
  src = lib.fileset.toSource {
    root = ./.;
    fileset = lib.fileset.unions [
      ./Makefile ./trigger6.h ./trigger6_layout.h ./trigger6_commands.c ./trigger6_connector.c
      ./trigger6_drv.c ./trigger6_transfer.c ./trigger6_stream.h ./trigger6_cursor.h ./trigger6_steps.h
    ];
  };
  postPatch = lib.optionalString (!hardwareCursor) ''
    echo 'ccflags-y += -DTRIGGER6_SOFTWARE_CURSOR' >> Makefile
  '' + lib.optionalString (cursor || rgb32) ''
    substituteInPlace Makefile --replace-fail 'trigger6-y' '${name}-y' \
      --replace-fail 'obj-m := trigger6.o' 'obj-m := ${name}.o'
    echo 'ccflags-y += -DTRIGGER6_CURSOR${lib.optionalString rgb32 " -DTRIGGER6_RGB32"}' >> Makefile
  '' + lib.optionalString trial ''
    cp ${jpegFixture}/trigger6_bars.h .
    substituteInPlace Makefile --replace-fail 'trigger6-y' 'trigger6_jpeg-y' \
      --replace-fail 'obj-m := trigger6.o' 'obj-m := trigger6_jpeg.o'
    echo 'ccflags-y += -DTRIGGER6_JPEG_TRIAL' >> Makefile
    ${lib.optionalString steps ''
      cp ${jpegFixture}/trigger6_steps_data.h .
      substituteInPlace Makefile --replace-fail trigger6_jpeg trigger6_steps
      echo 'ccflags-y += -DTRIGGER6_STEPS' >> Makefile
    ''}
    ${lib.optionalString stream ''
      substituteInPlace Makefile --replace-fail trigger6_jpeg trigger6_plane30
      echo 'ccflags-y += -DTRIGGER6_STREAM' >> Makefile
    ''}
  '';
  postBuild = lib.optionalString stream ''
    test -f trigger6_plane30.ko
  '';
  dontPatchELF = true;
  enableParallelBuilding = true;
  nativeBuildInputs = kernel.moduleBuildDependencies;
  makeFlags = [ "KSRC=${kernel.dev}/lib/modules/${kernel.modDirVersion}/build" ];
  installPhase = ''
    install -Dm644 ${name}.ko "$out/lib/modules/${kernel.modDirVersion}/extra/${name}.ko"
  '';
  meta.license = lib.licenses.gpl2Only;
}
