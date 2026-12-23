**Hecho con IA, sea cuidadoso. / Made with AI, use caution.**

# Trigger 6 · StarTech USB32HDES

[Español](#español) · [English](#english) · [NixOS](#nixos) · [Mediciones / Measurements](#mediciones--measurements)

## Español

**v0.2.7 es la primera versión de referencia funcional.** Este módulo experimental
DRM/KMS ofrece una salida HDMI para el adaptador USB identificado como
`0711:5601`. En la prueba local el vídeo en ventana se vio fluido y al cerrar
ventanas dejaron de quedar rastros. Conserva otra pantalla para recuperar la
sesión si falla la salida USB.

**¿Funcionará en otra máquina?** Comprueba el identificador con `lsusb` y la
velocidad con `lsusb -t`. Se probó un adaptador a 5000 Mb/s en NixOS x86_64,
Linux 6.18.70, Niri sobre Wayland, Ryzen 5 3500U con Radeon Vega 8 y un LG a
1920 × 1080, 60 Hz. Incluso con el mismo nombre comercial, otra revisión puede
usar otro chip. Recompila para el kernel de destino. Copiar el archivo
`.ko` puede fallar por diferencias de arquitectura, configuración o versión.
El flake también declara aarch64-linux, todavía sin validar en hardware.
La compatibilidad con otras GPU, compositores y versiones de DRM queda por probar.

**Ruta de imagen.** El controlador importa búferes PRIME lineales XRGB8888,
ARGB8888, XBGR8888 o ABGR8888 y convierte en CPU las zonas modificadas a BGR24.
El hilo de DRM y hasta tres tareas del kernel trabajan en franjas distintas.
Por debajo de 131072 píxeles se usa un solo hilo. Por defecto se envía el
cuadro completo por USB. A 1080p son 6,22 MB por envío. La ruta JPEG observada
en la captura sigue desactivada. [Notas sobre el protocolo](docs/protocolo.md).

## English

**v0.2.7 is the first working baseline.** This experimental DRM/KMS kernel
module provides one HDMI output for USB ID `0711:5601`. On the test machine,
windowed video looked smooth and closing windows left no visible trails.
Keep an independent display available in case the USB output freezes.

**Will it work on another machine?** Check the ID with `lsusb` and the link
speed with `lsusb -t`. Testing covered one 5000 Mb/s adapter on NixOS x86_64,
Linux 6.18.70, Niri on Wayland, a Ryzen 5 3500U with Radeon Vega 8 and an LG
at 1920 × 1080, 60 Hz. Different revisions may use another chip. Rebuild for
the target kernel. Copying a `.ko` can fail across architectures, kernel
configurations or releases. The flake also declares aarch64-linux, untested
on hardware. Other GPUs, compositors and DRM versions still need testing.

**Display path.** The driver imports linear XRGB8888, ARGB8888, XBGR8888 or
ABGR8888 PRIME buffers and converts changed regions to BGR24 on the CPU.
The DRM thread and up to three kernel workers process separate strips.
Updates below 131072 pixels use one thread. USB transfers default to full
frames, 6.22 MB each at 1080p. The JPEG path seen in the capture remains
disabled. Experimental row writes draw on
[mct-t6-linux](https://github.com/ramifriedman/mct-t6-linux/blob/master/kernel/trigger6_drv.c).

## NixOS

En el flake del sistema añade esta entrada junto a tu `nixpkgs` existente.
Incluye `trigger6` en los argumentos de `outputs`.

In your system flake, add this input alongside your existing `nixpkgs`.
Include `trigger6` in the arguments to `outputs`.

```nix
inputs.trigger6 = {
  url = "github:YoelPilier/trigger_6/v0.2.7";
  inputs.nixpkgs.follows = "nixpkgs";
};
```

Añade los dos elementos siguientes a la lista `modules` de tu `nixosSystem`,
conservando los módulos existentes. Los valores de rendimiento son los predeterminados.

Add these two entries to your existing `nixosSystem` modules list.
The performance settings shown are the defaults.

```nix
trigger6.nixosModules.default
{
  hardware.trigger6 = {
    enable = true;
    workers = 4;
    partial = false;
  };
}
```

Desde la configuración del sistema sustituye `myhost` por el nombre de tu
configuración. Guarda en Git tanto `flake.nix` como `flake.lock` para fijar la
revisión y su hash. El módulo usa `boot.kernelPackages` del equipo. Tras
comprobar la compilación, prepara el siguiente arranque y reinicia. Conserva
la generación anterior como respaldo. El alias USB permite la carga automática.

From the system configuration directory, replace `myhost` with your configuration
name. Commit both `flake.nix` and `flake.lock` to pin the revision and hash.
The module builds against the host's `boot.kernelPackages`. After verifying
the build, prepare the next boot and reboot. Keep the previous generation
available for rollback. The USB alias enables automatic loading.

```bash
nix flake lock
nixos-rebuild build --flake .#myhost
sudo nixos-rebuild boot --flake .#myhost
```

### Prueba temporal / Temporary test

Desde este repositorio, `nix build` usa el kernel predeterminado de su propio
nixpkgs. El script comprueba la versión activa antes de usar sudo y conserva
el módulo si ya está cargado. Para compilar fuera de Nix usa `make` con el árbol
de compilación del kernel instalado en `/lib/modules/$(uname -r)/build`.

From this repository, `nix build` uses its locked nixpkgs default kernel.
The script checks the running release before using sudo and preserves an
already loaded module. Outside Nix, run `make` with the matching kernel
build tree installed at `/lib/modules/$(uname -r)/build`.

```bash
nix flake check
nix build
uname -r
ls result/lib/modules
./insmod.sh
```

Evita sustituir el módulo durante una transferencia. Si se congela la salida,
desconecta el USB durante diez segundos. Para retirar el módulo temporal,
desconecta primero el adaptador y ejecuta `sudo rmmod trigger6`. Si sigue
en uso, reinicia sin forzar la descarga.

Avoid swapping drivers during transfers. If the output freezes, unplug USB
for ten seconds. To remove the temporary module, unplug the adapter first
and run `sudo rmmod trigger6`. If busy, reboot without forcing removal.

## Mediciones / Measurements

Niri con `vkcube`, seis segundos por pasada a 1080p, cuadros completos.
Son envíos encolados. El monitor puede presentar una cantidad distinta de imágenes.

Niri running `vkcube`, six seconds per run at 1080p with full frames.
These rates count queued submissions. Actual HDMI presentation rates may differ.

| Hilos / Threads | Envíos/s / Submissions/s | Conversión / Conversion | Espera USB / USB wait | Intervalo mediano / Median interval |
|---:|---:|---:|---:|---:|
| 1 | 10.3 | 80.71 ms | 10.52 ms | 90.4 ms |
| 4 | 29.5 | 19.14 ms | 10.94 ms | 33.8 ms |

Potencia media de `package-0` con vídeo en ventana, cuatro hilos y cuadros
completos. Cada muestra duró 15 segundos y registró cero errores USB.

Mean `package-0` power with windowed video, four threads and full frames.
Each sample lasted 15 seconds with zero USB errors.

| Vídeo / Video | W | CPU global / System CPU | Envíos/s / Submissions/s | MB/s |
|---|---:|---:|---:|---:|
| Pausado / Paused | 9.40 | 44.9% | 39.7 | 246.9 |
| Reproduciendo / Playing | 9.19 | 41.6% | 40.5 | 251.7 |

La pausa mantuvo casi la misma actividad USB. Estas dos muestras no permiten
atribuir un ahorro a la reproducción. El contador incluye otras cargas del
procesador y no mide el consumo total del equipo ni el del adaptador USB.
Para investigar el reposo, repite la medición con un escritorio estático,
sin animaciones y con el puntero quieto.

USB activity stayed high while paused. These samples cannot establish an
energy saving during playback. Package power includes other workloads and
excludes a separate measurement of the USB adapter or whole system. For an
idle baseline, repeat on a static desktop with animations off and a still pointer.

### Herramientas / Tools

```bash
journalctl -k -b | grep -Ei 'trigger6|0711|5601'
python3 tools/monitor.py --seconds 10
python3 tools/power.py --compare
./parallel.sh
```

- `monitor.py` muestra tasas, errores y tiempos de conversión. / Reports rates, errors and conversion times.
- `power.py` necesita un adaptador y el contador powercap `package-0`. Puede pedir sudo para leerlo. / Requires one adapter and a powercap `package-0` counter. May request sudo to read it.
- `parallel.sh` requiere Niri, `vkcube` y sudo. Compara límites de 1 y 4 hilos y restaura el valor inicial. / Requires Niri, `vkcube` and sudo. Compares 1 and 4 threads and restores the original limit.
- `partial.sh` activa filas experimentales para cambios pequeños. `full.sh` restaura cuadros completos. Ambos usan sudo. / Enables experimental row writes for small updates. Run `full.sh` to restore full frames. Both use sudo.
- `bench.sh` compara ambos modos con el cubo. `compare.sh` usa la ventana actual. Ambos terminan en modo completo. / Compares both modes with the cube. Use `compare.sh` for the current window. Both finish in full-frame mode.

GPL-2.0-only
