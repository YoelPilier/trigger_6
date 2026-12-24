{ pkgs }:
pkgs.runCommandCC "trigger6-vulkan" {
  nativeBuildInputs = [ pkgs.glslang ];
  buildInputs = [ pkgs.vulkan-headers pkgs.vulkan-loader ];
} ''
  mkdir -p "$out/bin"
  glslangValidator -V --target-env vulkan1.0 -o "$out/convert.spv" ${./tools/nv12.comp}
  c++ -std=c++17 -O2 -Wall -Wextra -Werror -DSHADER_PATH=\"$out/convert.spv\" \
    ${./tools/vk_nv12.cpp} -lvulkan -o "$out/bin/trigger6-vulkan"
  "$out/bin/trigger6-vulkan" --self-test
  echo '#!${pkgs.python3}/bin/python3 -I' > "$out/bin/trigger6-bridge"
  cat ${./tools/vk_bridge.py} >> "$out/bin/trigger6-bridge"
  chmod +x "$out/bin/trigger6-bridge"
''
