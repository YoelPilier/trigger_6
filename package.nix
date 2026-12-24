{ lib, kernel, jpegFixture ? null, stream ? false, steps ? false, cursor ? false, rgb32 ? false, hardwareCursor ? true, nv12 ? false, vk ? false, service ? false }:
assert !service || (!vk && jpegFixture == null && !stream && !steps && !cursor && !rgb32 && !nv12);
let
  trial = jpegFixture != null;
  name = if vk then "trigger6_adaptive" else if nv12 then "trigger6_nvack" else if rgb32 then "trigger6_rgb32" else if cursor then "trigger6_cursor" else if steps then "trigger6_steps" else if stream then "trigger6_plane30" else if trial then "trigger6_jpeg" else "trigger6";
in
kernel.stdenv.mkDerivation {
  pname = name;
  version = if service then "0.2.23" else if vk then "0.2.22" else if nv12 then "0.2.17.1" else if rgb32 then "0.2.14" else if cursor then "0.2.13" else if steps then "0.2.10" else if stream then "0.2.12" else if trial then "0.2.8" else "0.2.15";
  src = lib.fileset.toSource {
    root = ./.;
    fileset = lib.fileset.unions [
      ./Makefile ./trigger6.h ./trigger6_layout.h ./trigger6_commands.c ./trigger6_connector.c
      ./trigger6_drv.c ./trigger6_transfer.c ./trigger6_stream.h ./trigger6_cursor.h ./trigger6_steps.h ./trigger6_nv12.h
    ];
  };
  postPatch = lib.optionalString service ''
    echo 'ccflags-y += -DTRIGGER6_SERVICE -DTRIGGER6_VK -DTRIGGER6_STREAM -DTRIGGER6_STEPS -DTRIGGER6_NV12_TRIAL -DTRIGGER6_JPEG_TRIAL' >> Makefile
  '' + lib.optionalString (!hardwareCursor) ''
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
    ${lib.optionalString nv12 ''
      substituteInPlace Makefile --replace-fail trigger6_jpeg ${name}
      echo 'ccflags-y += -DTRIGGER6_STEPS -DTRIGGER6_NV12_TRIAL${lib.optionalString vk " -DTRIGGER6_STREAM -DTRIGGER6_VK"}' >> Makefile
    ''}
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
