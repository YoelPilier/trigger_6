**Hecho con IA, sea cuidadoso. / Made with AI, use caution.**

# Trigger 6 · StarTech USB32HDES

[Español](#español) · [English](#english) · [NixOS](#nixos) · [Mediciones / Measurements](#mediciones--measurements)

## Español

**NixOS instala la 0.2.15 por defecto.** La [variante 0.2.23 con Vulkan](#vulkan-nixos)
es opcional y experimental. La configuración predeterminada incluye el cursor por hardware de la
0.2.14 y omite actualizaciones pequeñas si los píxeles BGR24 son idénticos.
Mantiene desactivados los envíos parciales, JPEG y RGB32. La primera
versión de referencia funcional sigue disponible como `v0.2.7`.

Este módulo experimental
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

**NixOS installs 0.2.15 by default.** The [0.2.23 Vulkan variant](#vulkan-nixos)
is optional and experimental. The default includes the 0.2.14 hardware
cursor and skips small updates when BGR24 pixels are identical. Partial
writes, JPEG and RGB32 remain off. The first working baseline is available
as `v0.2.7`.

This experimental DRM/KMS kernel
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
  url = "github:YoelPilier/trigger_6/main";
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
    hardwareCursor = true;
    skipUnchanged = true;
  };
}
```

<a id="vulkan-nixos"></a>

### Vulkan opcional / Optional Vulkan · 0.2.23

La entrada de `main` incluye esta opción. Si ya usas el módulo, actualiza
la entrada con `nix flake update trigger6` en tu configuración de NixOS.
Sustituye el bloque de opciones anterior por el siguiente. Conserva el
`flake.lock` para reproducir la misma revisión en otro equipo.

The `main` input includes this option. If you already use the module, run
`nix flake update trigger6` in your NixOS configuration. Replace the
settings above with the following block. Keep `flake.lock` to reproduce the
same revision on another machine.

```nix
hardware.trigger6 = {
  enable = true;
  workers = 4;
  hardwareCursor = true;
  skipUnchanged = true;
  partial = false;
  vulkan = {
    enable = true;
    maxFps = 60;
  };
};
```

Se admite 30 o 60. El servicio de systemd se solicita al aparecer
`/dev/trigger6nv12`. Usa una cuenta de sistema dedicada con acceso al
grupo `render` y a los píxeles del escritorio. La variante instalada
usa un solo módulo `trigger6`. Arranca en BGR24 y comprueba Vulkan antes
de solicitar NV12 a 1920 × 1080. No ejecutes las pruebas de recarga con
esta variante instalada. Para detener la conversión temporalmente usa
`sudo systemctl stop trigger6-vulkan`. Para regresar a la variante estable
desactiva `hardware.trigger6.vulkan.enable`, reconstruye y reinicia.
La integración de arranque aún requiere validación en el monitor físico.

Choose 30 or 60. The device node `/dev/trigger6nv12` requests a systemd
service running under a dedicated system account with access to the
`render` group and desktop pixels. A single `trigger6` module starts in
BGR24 and the service checks Vulkan before requesting 1920 × 1080 NV12.
Avoid module reload tests with this variant installed. Temporarily stop
conversion with `sudo systemctl stop trigger6-vulkan`. Disable
`hardware.trigger6.vulkan.enable`, rebuild and reboot to return to the
stable module. Startup on the physical monitor still needs validation.

Después de reiniciar, comprueba el servicio y los contadores de envíos,
respuestas y restauraciones. After reboot, check the service and the
submission, reply and restoration counters.

```bash
systemctl status trigger6-vulkan
journalctl -b -u trigger6-vulkan -n 30
cat /sys/bus/usb/drivers/trigger6/*:*/jpeg_stats
```

### Aplicar la configuración / Apply the configuration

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

Si ya tienes `trigger6` en el archivo de bloqueo, usa `nix flake update trigger6`
en la configuración del sistema para actualizar solo esa entrada antes de
reconstruir. Seguir `main` conserva la revisión fijada en `flake.lock` hasta
que la actualices. Si el puntero falla, prueba `hardwareCursor = false;`.
Para desactivar la comparación de cuadros con `partial = false;`, usa
`skipUnchanged = false;`. Si vuelves a `v0.2.7`, quita ambas opciones nuevas.

If `trigger6` is already locked, run `nix flake update trigger6` from the
system configuration to update only that input before rebuilding. Tracking
`main` keeps the revision pinned in `flake.lock` until you update it.
Try `hardwareCursor = false;` for pointer issues. With `partial = false;`,
set `skipUnchanged = false;` to disable frame comparison. Remove both new
options if reverting to `v0.2.7`.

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

### 0.2.8 experimental / Experimental 0.2.8

Con `partial=true`, si hay una copia válida y cambian menos de 131072
píxeles según el compositor, el controlador compara los bytes BGR24 por fila.
Omite cuadros idénticos y limita las escrituras a las filas que difieren dentro
de cada franja. Se mantienen los límites de tres franjas y un octavo de la
altura. El contador `skipped_frames` registra las omisiones. Pendiente de
validación física. La referencia reproducible sigue siendo `v0.2.7`.

With `partial=true`, a valid cache and fewer than 131072 pixels of reported
damage, the driver compares BGR24 bytes per row. It skips identical frames
and trims unchanged rows from the ends of each strip. The existing limits of
three strips and one eighth of the display height still apply. `skipped_frames`
counts suppressed submissions. Hardware validation is pending. Keep using
`v0.2.7` for the tested baseline.

```bash
python3 tools/probe.py
sudo python3 -I tools/probe.py --live
```

La primera orden lee la captura. La segunda consulta un único adaptador
mediante solicitudes USB de entrada, sin cambiar el modo. Una coincidencia
de identificadores no garantiza compatibilidad con JPEG en la salida 0.

The first command reads the capture. The second queries one adapter using
USB control IN requests without changing display modes. Matching IDs alone
cannot establish JPEG support on output 0.

### JPEG en la salida 0 / JPEG on output 0

**Prueba física confirmada en el USB32HDES.** Con la variante de kernel
`trigger6_jpeg` 0.2.8, el LG mostró ocho barras verticales a 1920 × 1080
durante dos segundos y volvió al escritorio. El adaptador recibió un único
paquete de vídeo JPEG de 36 832 bytes. El escritorio sigue usando BGR24.
Queda por medir la velocidad y el consumo al codificar imágenes en tiempo real.
[Detalles del ensayo](docs/protocolo.md#ensayo-físico-en-el-usb32hdes).

**Confirmed on the USB32HDES.** With the `trigger6_jpeg` 0.2.8 kernel variant,
the LG displayed eight vertical bars at 1920 × 1080 for two seconds, then
returned to the desktop. The adapter received one 36,832-byte JPEG video
packet. The desktop still uses BGR24. Continuous encoding throughput and
power consumption remain unmeasured.

En una [traza pública del JUA365](docs/protocolo.md#windows-con-la-salida-0-activa-en-otro-modelo-t6)
se verificaron 11 JPEG completos y dos regiones con solo la salida 0 activa.
El modo `--timeline` permite repetir el análisis sin conectar ningún dispositivo.

In a [public JUA365 trace](docs/protocolo.md#windows-con-la-salida-0-activa-en-otro-modelo-t6),
11 full JPEG packets and two regions were verified with only output 0 enabled.
Use `--timeline` to reproduce the analysis offline. The StarTech firmware differs.

### Prueba local JPEG / Offline JPEG test

`./jpeg.sh` genera ocho barras verticales a 1080p y valida la decodificación,
el formato de los paquetes y sus límites sin acceder al USB. La prueba física
por usbfs se retiró tras un bloqueo durante el envío de la primera imagen
BGR24. El envío JPEG nunca llegó a iniciarse. Volver a vincular el módulo
no recuperó la transferencia. En ese caso apaga la salida USB y desconecta
el adaptador físicamente durante diez segundos antes de reconectarlo.

`./jpeg.sh` generates eight vertical bars at 1080p and validates decoding,
packet layout and bounds without accessing USB. The usbfs hardware trial
was removed after the first BGR24 transfer timed out before JPEG transmission.
Rebinding the driver did not restore transfers. If this occurs, turn off
the USB display and unplug the adapter for ten seconds before reconnecting.

### Ensayo JPEG dentro del kernel / In-kernel JPEG trial

`nix build .#jpeg-module` compila una variante separada, `trigger6_jpeg.ko`.
El módulo normal y la configuración NixOS predeterminada excluyen esta prueba.
`./kernel-jpeg.sh` verifica la compilación para el kernel activo sin cargarla.

El modo `./kernel-jpeg.sh --live` solo sirve para la sesión de laboratorio con
Niri y el módulo temporal `trigger6_parallel` de la 0.2.7 ya activo. Guarda tu
trabajo y conserva una pantalla independiente. Sigue los avisos de reconexión
USB. El script solicita sudo, comprueba la transmisión BGR24 y pide al kernel
que envíe un único patrón JPEG. El atributo de escritura `jpeg_trial` de la
interfaz acepta únicamente `bars`, una vez por vinculación. Exige 1920 × 1080,
la revisión 1010, la imagen de firmware 01140917, salida 0 conectada, salida 1
desconectada y cuadros completos sin errores.

Durante dos segundos el controlador conserva las actualizaciones del escritorio
en memoria y después intenta enviar una imagen BGR24 completa. La dirección
de entrada de 8 MiB es experimental. Si se bloquea el adaptador o necesitas
volver a la versión de referencia, ejecuta `./recover.sh` y sigue los avisos.
La prueba no comprime el escritorio ni modifica la configuración de arranque.

`nix build .#jpeg-module` builds a separate `trigger6_jpeg.ko`. The regular
module and default NixOS configuration exclude this test. Run
`./kernel-jpeg.sh` to check the build without loading it.

`./kernel-jpeg.sh --live` targets the Niri lab session with the temporary
0.2.7 `trigger6_parallel` module already active. Save your work, keep another
display available and follow the USB reconnection prompts. The script uses
sudo and checks raw display traffic first. The write-only interface attribute
`jpeg_trial` accepts only `bars` once per binding. It requires 1920 × 1080,
revision 1010, firmware image 01140917, only output 0 connected and error-free
full frames. The kernel sends one fixed JPEG at an experimental 8 MiB address,
caches desktop changes for two seconds and then attempts a full BGR24 refresh.
Use `./recover.sh` to revert to the lab baseline if the display freezes.
This exercise does not encode the desktop or change the boot configuration.

### 0.2.9 · JPEG continuo desactivado / Continuous JPEG disabled

La prueba de vídeo produjo píxeles y colores mezclados. Tras volver a BGR24,
la cadencia cayó a unos 4 envíos/s. Se retiró el modo `--live` del lanzador
y del compresor. Usa la versión de referencia `v0.2.7` en BGR24.
`./stream.sh` mide únicamente la compresión de un patrón sintético en CPU.

Video playback produced scrambled pixels and colors. After the switch back
to BGR24, throughput fell to about 4 submissions/s. Both the launcher and
encoder now reject `--live`. Use the `v0.2.7` BGR24 baseline.
`./stream.sh` only benchmarks CPU compression of a synthetic pattern.

| Versión y modo / Version and mode | Envíos/s / Submissions/s | MB/s | CPU global / System CPU | W package |
|---|---:|---:|---:|---:|
| BGR24 | 39.2 | 243.9 | 28.2% | 8.86 |
| JPEG 4:2:0 | 26.3 | 10.1 | 37.3% | 10.06 |

Ambas muestras de 10 s tuvieron cero errores USB. El resultado visual
demostró que una transferencia sin errores es insuficiente para validar
la presentación. Queda pendiente determinar la causa. El ensayo local del
flake verifica los colores tras comprimir BGR mediante libjpeg-turbo,
fragmentar y reensamblar por software y decodificar con djpeg.

Both 10-second samples recorded zero USB errors despite visible corruption.
The cause remains unresolved. The offline flake check verifies color swatches
after BGR encoding with libjpeg-turbo, software fragmentation, reassembly
and decoding with djpeg. This check cannot validate device memory or timing.

### 0.2.10 · Secuencia de diagnóstico / Diagnostic sequence

`./steps.sh` verifica el módulo de laboratorio sin cargarlo. El flake genera
tres imágenes a 1080p y valida sus colores, marcadores de reinicio JPEG y
fragmentación. En la sesión de Niri con `trigger6_parallel` 0.2.7 activo,
`./steps.sh --live` requiere sudo y una desconexión USB guiada. Guarda el
trabajo y conserva una pantalla independiente. Si la salida queda congelada
o el escritorio vuelve lento, usa `./recover.sh`. La transmisión continua
permanece desactivada.

`./steps.sh` checks the lab module without loading it. The flake builds three
1080p images and checks colors, JPEG restart markers and fragmentation.
In the Niri lab session with `trigger6_parallel` 0.2.7 active,
`./steps.sh --live` needs sudo and a guided USB reconnection. Save your work
and keep another display available. Run `./recover.sh` if the output freezes
or the desktop slows down. Continuous streaming remains disabled.

| Paso / Step | Imagen / Image | DRI | Fragmentos / Fragments |
|---|---|---:|---:|
| 1 | Barras originales / Original bars | 0 | 1 |
| 2 | Barras invertidas / Reversed bars | 1 | 1 |
| 3 | Textura y colores arriba / Texture with color strip on top | 1 | 5 |

El módulo espera una respuesta de 64 bytes por el endpoint 0x83 con el
número de secuencia de cada JPEG antes de continuar. Ante una respuesta
ausente intenta restaurar BGR24. Los contadores indican envíos USB,
respuestas coincidentes y reenvío del escritorio. Confirma la imagen a ojo.

The module waits for a 64-byte event on endpoint 0x83 matching the JPEG
sequence before proceeding. On a missing response it attempts a BGR24
refresh. The counters report USB submissions, matching events and desktop
resubmission. Verify the displayed images visually.

**Resultado en el USB32HDES probado.** Se vieron correctamente los tres
patrones, llegaron las tres respuestas y volvió el escritorio BGR24 sin
errores USB. El ensayo espacia los patrones 1,2 segundos. El vídeo JPEG
continuo sigue sin validar.

**Result on the tested USB32HDES.** All three patterns displayed correctly,
all three sequence replies arrived and the BGR24 desktop resumed without USB
errors. Patterns were held for 1.2 seconds each. Continuous JPEG video remains
unverified with this method.

### 0.2.12 · Ensayo a 30 envíos/s / 30 submissions/s trial

`./play30.sh` verifica el módulo de prueba y mide la compresión en CPU sin
cargarlo. `./play30.sh --live` requiere Niri, sudo, el módulo temporal de
recuperación `trigger6_parallel` y una pantalla independiente. Guarda el
trabajo y sigue los avisos de reconexión. Mantén el mismo vídeo en el LG
durante la comparación. Se miden 10 s de BGR24 y hasta 12 s de JPEG a 1080p.
Conserva `./recover.sh` para volver a la versión 0.2.7 si el LG se bloquea.

El cliente lee la pantalla USB completa en memoria a través de
`/dev/trigger6-plane30`. No guarda ni transmite capturas por red. El módulo
permite un JPEG pendiente y espera su respuesta antes del siguiente. Si
falta la respuesta, intenta volver a BGR24. La tasa mide confirmaciones de
secuencia. Comprueba visualmente los colores, la fluidez y la recuperación.
El módulo de laboratorio permanece cargado y el compresor termina solo.

`./play30.sh` checks the test module and benchmarks CPU encoding without
loading the driver. `./play30.sh --live` requires Niri, sudo, the temporary
`trigger6_parallel` recovery module and an independent display. Save your
work and follow the USB reconnection prompts. Keep the same video playing
on the LG during the 10-second BGR24 baseline and up to 12 seconds of JPEG
at 1080p. Use `./recover.sh` to revert to 0.2.7 if the display freezes.

The client reads the whole USB display in memory via `/dev/trigger6-plane30`
without recording or uploading it. The driver waits for a matching sequence
reply before submitting the next JPEG and attempts a BGR24 refresh if a
reply is missing. The rate counts replies. Check colors, motion and recovery
visually. The test module remains loaded after the encoder exits.

**Mediciones a 1080p / 1080p measurements**

| Versión y modo / Version and mode | Envíos/s / Submissions/s | USB MB/s | CPU global / System CPU | Potencia del procesador / Package power |
| --- | ---: | ---: | ---: | ---: |
| 0.2.11 BGR24 | 26.1 | 162.2 | 51.1% | 10.36 W |
| 0.2.11 JPEG | 14.5 | 5.9 | 77.2% | 11.67 W |
| 0.2.12 BGR24 | 28.5 | 177.1 | 46.0% | 9.84 W |
| 0.2.12 JPEG | 20.3 | 8.0 | 57.6% | 10.57 W |

En la 0.2.11, JPEG redujo el tráfico USB un 96,4 % y aumentó el consumo
del procesador en 1,31 W. El chip respondió a los 172 envíos, pero apareció
una línea de barras de colores en la barra de estado. La 0.2.12 separa el
destino de la imagen JPEG de la zona BGR24 para investigar esa línea.
La línea reapareció durante JPEG y el escritorio volvió a verse bien al salir.
En la 0.2.12, JPEG redujo el tráfico USB un 95,5 % y consumió 0,73 W más
en el procesador. Las tasas de la tabla corresponden a las ventanas de
medición de energía de unos 10 s. Recomendamos BGR24 para el uso diario.

In 0.2.11 JPEG reduced USB traffic by 96.4% and increased processor
package power by 1.31 W. The chip replied to all 172 submissions, yet a
line of colored bars appeared in the status bar. Version 0.2.12 moves the
decoded image outside the BGR24 region to investigate the artifact.
The line reappeared during JPEG and the desktop looked normal after the test.
In 0.2.12 JPEG reduced USB traffic by 95.5% and increased processor package
power by 0.73 W. Rates in the table cover the roughly 10-second power
measurement windows. We recommend BGR24 for daily use.

### Cursor por hardware / Hardware cursor

Prueba experimental para un solo adaptador 0711:5601 rev. 1010 con la salida
0 activa a 1080p. Con el escritorio quieto, observa si aparece una segunda
cruz blanca con borde negro durante tres segundos. La prueba usa la ranura
5 del adaptador. Deja el puntero de Niri bajo el control del compositor.
Evita ejecutar otros ensayos al mismo tiempo.

Experimental test for one 0711:5601 rev. 1010 adapter with output 0 active
at 1080p. Keep the desktop still and watch for a second white cross with a
black outline for three seconds. This uses cursor slot 5 on the adapter.
Niri still manages the desktop pointer. Run this test on its own.

| Acción / Action | Comando / Command |
| --- | --- |
| Simular sin acceso USB / Simulate without USB | `python3 -I tools/cursor.py` |
| Probar en el monitor / Test on the display | `sudo python3 -I tools/cursor.py --live` |
| Ocultar si queda visible / Hide if still visible | `sudo python3 -I tools/cursor.py --hide` |

### 0.2.13 · Plano DRM experimental / Experimental DRM plane

La cruz independiente se vio en el USB32HDES de prueba. Para comprobar
si Niri usa el cursor del adaptador, `./cursor.sh` compila y verifica el
módulo y `./cursor.sh --live` compara dos muestras de 10 segundos. Requiere
Niri, sudo, un contador de energía package-0 y el módulo temporal de
recuperación `trigger6_parallel`. Guarda el trabajo, pausa el vídeo y sigue
los avisos de reconexión. Mueve el puntero sobre el mismo fondo durante
ambas muestras. Usa `./recover.sh` si falla. El módulo de prueba queda
activo hasta cambiarlo o reiniciar. Evita la prueba de la cruz con este
módulo porque ambas usan la misma ranura.

The independent cross appeared on the tested USB32HDES. To check whether
Niri uses the adapter cursor, `./cursor.sh` builds and checks the module
and `./cursor.sh --live` compares two 10-second samples. This requires Niri,
sudo, a package-0 energy counter and the temporary `trigger6_parallel`
recovery module. Save your work, pause video and follow the reconnection
prompts. Move the pointer over the same background in both samples.
Use `./recover.sh` if needed. The test module remains active until replaced
or rebooted. Avoid the standalone cross test while this module is active
because both use the same slot.

Niri usó el plano en el LG de prueba. Se observó un defecto visual en el puntero
que sigue en investigación. En la primera comparación el tráfico de vídeo bajó de
352,8 a 211,1 MB/s y el uso global de CPU subió del 11,2 % al 13,8 %.
Las [mediciones](docs/protocolo.md) aún no demuestran ahorro de CPU.

Niri used the plane on the test LG and the user later reported a visual
issue with the pointer. In the first comparison video traffic dropped from 352.8 to
211.1 MB/s while system CPU usage rose from 11.2% to 13.8%.
The [measurements](docs/protocolo.md) have yet to show a CPU saving.

### 0.2.14 · Prueba RGB32 / RGB32 trial

`./rgb32.sh` solo compila y verifica el módulo. Para probar el adaptador,
`./rgb32.sh --live` requiere el mismo entorno de recuperación que la prueba
del cursor y una salida activa a 1920 × 1080. Guarda el trabajo y sigue los
avisos de reconexión USB. Comprueba el puntero entrando y saliendo del LG.
Con el mismo vídeo en movimiento, compara 10 s en BGR24 con 10 s en RGB32.
El script solicita volver a BGR24 al salir. El cambio se aplica en la
siguiente actualización del escritorio. Si falla, usa `./recover.sh`.

`./rgb32.sh` only builds and checks the module. Testing the adapter with
`./rgb32.sh --live` requires the cursor test recovery setup and an active
1920 × 1080 output. Save your work and follow the USB reconnection prompts.
Check the pointer as it enters and leaves the LG. Keep the same video
playing for 10 s of BGR24 and 10 s of RGB32. The script requests BGR24 on
exit. The switch takes effect on the next desktop update. Use
`./recover.sh` if the display fails.

La primera prueba de la 0.2.14 mostró el cursor correcto tras varias
entradas al LG y colores correctos en RGB32. BGR24 alcanzó 33,6 envíos/s
y RGB32 alcanzó 29,8. Mantenemos BGR24 por defecto. Consulta las
[mediciones de preparación, USB y consumo](docs/protocolo.md).

The first 0.2.14 trial showed a correct pointer across repeated entries
onto the LG and correct colors in RGB32. BGR24 reached 33.6 submissions/s
and RGB32 reached 29.8. BGR24 remains the default. See the
[preparation, USB and power measurements](docs/protocolo.md).

### 0.2.17.1 · Ensayo NV12 / NV12 trial

El script experimental `./nv12.sh` compila y verifica
el módulo temporal. El controlador normal de NixOS sigue en la 0.2.15.
Para la prueba física se requiere esa versión activa, Niri, sudo y un único
USB32HDES compatible en 1080p. Guarda tu trabajo, usa una terminal de la
pantalla principal y ejecuta `./nv12.sh --live`. Reconecta el USB cuando
se indique al inicio y al final. Busca barras de color, grises, colores invertidos y colores con franja
blanca horizontal en el LG durante cinco segundos. Si se interrumpe, usa `./nv12.sh --back` para recuperar
el módulo del sistema. Consulta los [detalles del ensayo](docs/protocolo.md).

The experimental script `./nv12.sh` builds and checks
the temporary module. The normal NixOS driver stays at 0.2.15. The live
test requires that driver active, Niri, sudo and one compatible USB32HDES
at 1080p. Save your work, run `./nv12.sh --live` on the main display and
reconnect USB when prompted at the start and end. Watch the LG for color
bars, grayscale, reversed colors and colors with a horizontal white stripe.
If interrupted, use `./nv12.sh --back` to recover the system driver.

**Resultado 0.2.17.1.** En el USB32HDES se vieron los cuatro patrones
NV12 a 1080p, con cuatro respuestas y una restauración BGR24. Falta medir
vídeo continuo, calidad de texto y consumo.

**0.2.17.1 result.** The USB32HDES displayed all four 1080p NV12 patterns
with four matching replies and one BGR24 restoration. Continuous video,
text quality and power consumption remain untested.

### Vulkan Compute · 0.2.18 (experimental)

**Español**. Ejecuta `./vulkan.sh` para comprobar la GPU y compilar el
módulo sin cambiar la pantalla. El conversor usa Vulkan 1.0, descarta
dispositivos de software identificados como CPU y verifica cada byte de un
cuadro sintético frente a una referencia por CPU. Si falla, conserva BGR24.
Probado localmente con RADV en Vega 8. Falta verificar Intel y NVIDIA.

Para medir el dispositivo, guarda tu trabajo y ejecuta `./vulkan.sh --live`
desde la pantalla principal. Requiere Niri, sudo, un único USB32HDES, el
módulo de NixOS cargado y el contador de energía de paquete. Reconecta el
USB cuando se indique al principio y al final. Mantén el mismo vídeo en
el LG a 1080p durante 25 s. Compara 10 s de BGR24 con 10 s de NV12
(limitado a 30 envíos/s). Revisa la fluidez y los bordes del texto de color.
Si se interrumpe, ejecuta `./vulkan.sh --back`.

La GPU del equipo convierte la copia BGR24 del escritorio a NV12. El
adaptador recibe 3,11 MB por cuadro y gestiona la salida HDMI. La CPU
todavía prepara BGR24 y mueve datos entre procesos. Las imágenes se
procesan localmente en memoria. Los vatios corresponden al paquete del
procesador y los cuadros/s cuentan envíos USB. Compara también julios por
cuadro si las tasas difieren.

**English**. Run `./vulkan.sh` to check the GPU and build the module
without switching displays. The Vulkan 1.0 converter skips CPU devices
and checks every byte of a synthetic frame against a CPU reference.
Failure leaves BGR24 active. Tested locally with RADV on Vega 8.
Intel and NVIDIA remain unverified.

Save your work and run `./vulkan.sh --live` from the primary display.
This requires Niri, sudo, one USB32HDES, the loaded NixOS driver and a
package energy counter. Reconnect USB when prompted at the start and end.
Play the same video on the 1080p LG for 25 seconds. The trial measures
10 seconds each of BGR24 and NV12 (capped at 30 submissions/s). Check motion
and colored text edges. If interrupted, run `./vulkan.sh --back`.

The host GPU converts the desktop BGR24 cache to NV12. The adapter
receives 3.11 MB per frame and drives HDMI. The CPU still prepares BGR24
and moves data between processes. Frames are processed locally in memory.
Power measures the processor package and frame rates count USB submissions.
Compare joules per frame as well when rates differ.

**Resultado 0.2.18**. Vídeo normal a 1080p, 282 respuestas de 282 envíos.
El tráfico bajó de 240,1 a 74,8 MB/s, pero la potencia del paquete subió de
8,62 a 11,36 W y la cadencia bajó de 38,6 a 24,0 envíos/s. Se recomienda
mantener BGR24. [Mediciones y límites de la prueba](docs/protocolo.md#primera-prueba-de-vídeo-continuo-en-el-usb32hdes).

**0.2.18 result**. Video looked normal at 1080p with 282 replies for 282
submissions. Traffic fell from 240.1 to 74.8 MB/s, while package power rose
from 8.62 to 11.36 W and submissions fell from 38.6 to 24.0 per second.
Keep BGR24 for daily use. [Measurements and limitations in Spanish](docs/protocolo.md#primera-prueba-de-vídeo-continuo-en-el-usb32hdes).

### 0.2.19 · Primera captura de 32 bits / First 32-bit capture

La 0.2.19 usó `trigger6_rawvk`. La GPU
convierte los píxeles de 32 bits de DRM a NV12. Se evita preparar BGR24
en cada actualización y se usa memoria compartida entre procesos.
Aún hay copias por CPU. El contador DMA-BUF describe la entrada a DRM.
La recuperación sigue disponible con `./vulkan.sh --back`.

Version 0.2.19 used `trigger6_rawvk`. The GPU
converts 32-bit DRM pixels to NV12, skipping per-update BGR24 conversion.
The processes share memory. CPU copies remain and the DMA-BUF counter
describes DRM input. Use `./vulkan.sh --back` for recovery.

### 0.2.20 · Copia paralela / Parallel copy

La 0.2.19 bajó de 35,9 a 9,2 envíos/s al activar NV12. La 0.2.20
(`trigger6_wcvk`) prueba la copia en paralelo con `drm_memcpy_from_wc`
y mide por separado la espera del bloqueo. Ejecuta `./vulkan.sh` para
verificar la compilación y la GPU. Para medir el vídeo, sigue las
precauciones de la sección 0.2.18 y ejecuta `./vulkan.sh --live`.
Usa `./vulkan.sh --back` si se interrumpe. BGR24 sigue siendo la opción
recomendada para uso diario.

Version 0.2.19 dropped from 35.9 to 9.2 submissions/s when NV12 was enabled.
Version 0.2.20 (`trigger6_wcvk`) tests parallel copies with
`drm_memcpy_from_wc` and measures lock contention separately. Run
`./vulkan.sh` to check the build and GPU. For live video, follow the
precautions in the 0.2.18 section and run `./vulkan.sh --live`.
Use `./vulkan.sh --back` if interrupted. BGR24 remains recommended for daily use.

### 0.2.21 · Prueba actual / Current trial

La 0.2.20 logró 29,8 envíos/s en NV12 sin congelaciones. La CPU global
bajó de 67,3 % a 54,7 % y la potencia del paquete subió de 10,07 a 12,04 W.
Apareció un artefacto breve al entrar y salir de NV12. La 0.2.21
(`trigger6_slots`) separa las regiones de memoria de BGR24 y NV12 para
investigar el problema. En la prueba con el USB32HDES y el LG, ambas
transiciones se vieron sin artefactos. El paquete registró 9,75 W en NV12 y
9,98 W en BGR24 en una prueba corta. Con `./vulkan.sh --live`, observa ambos cambios
de formato. Sigue las precauciones indicadas en la sección 0.2.18.
Recuperación con `./vulkan.sh --back`.

Version 0.2.20 reached 29.8 NV12 submissions/s without freezing. System CPU
usage fell from 67.3% to 54.7% while package power rose from 10.07 to 12.04 W.
A brief artifact appeared at both format changes. Version 0.2.21
(`trigger6_slots`) assigns separate memory regions to BGR24 and NV12 to
test for overlap. Both transitions appeared artifact-free on the tested
USB32HDES and LG monitor. Package power was 9.75 W in NV12 and
9.98 W in BGR24 in one short trial.
Watch both transitions during `./vulkan.sh --live`.
Follow the precautions in section 0.2.18. Recover with `./vulkan.sh --back`.

### NV12 a 30 y 60 / NV12 at 30 and 60

Guarda el trabajo y ejecuta `./vulkan.sh --live60` en la pantalla principal.
Sigue los avisos de sudo y reconexión USB. Cuando se solicite, deja un vídeo
1080p de 60 fps en el LG durante 30 segundos. Se comparan dos límites de
envío NV12 con una breve vuelta a BGR24 entre ellos. En la fase de 60,
observa si hay tirones y revisa el p95 de los intervalos entre respuestas.
Para repetir la comparación original BGR24/NV12 usa `./vulkan.sh --live`.
Si se interrumpe, ejecuta `./vulkan.sh --back`.

Save your work and run `./vulkan.sh --live60` on the primary display.
Follow the sudo and USB reconnection prompts. When prompted, keep a
1080p60 video playing on the LG for 30 seconds. The two NV12 rate limits
are separated by a brief return to BGR24. During the 60 phase, check for
stutter and review the p95 interval between replies. Use
`./vulkan.sh --live` for the original BGR24/NV12 comparison and
`./vulkan.sh --back` for recovery.

### 0.2.22 · Modo adaptativo experimental / Experimental adaptive mode

Con la 0.2.21 a 1080p, el límite de 60 llegó a 58,5 envíos/s y 11,94 W
de paquete, frente a 29,9 envíos/s y 10,95 W con límite de 30. El adaptador
respondió a los 701 envíos de la fase rápida. La 0.2.22 omite imágenes
idénticas antes de despertar Vulkan. El controlador diario sigue en BGR24.

Guarda tu trabajo, usa la pantalla principal y ejecuta
`./vulkan.sh --adaptive`. Sigue los avisos de sudo y reconexión USB. Al
pedir Intro, reproduce vídeo 1080p60 en el LG. Pausa y reanuda al recibir
los avisos. Dispones de cuatro segundos para cada cambio. Se miden tres
ventanas de diez segundos dentro de una sola sesión de 42 s. Si se
interrumpe, usa `./vulkan.sh --back`.

At 1080p, version 0.2.21 reached 58.5 submissions/s at 11.94 W package power
with the 60 cap, compared with 29.9 submissions/s at 10.95 W with the 30
cap. The adapter acknowledged all 701 fast-phase submissions. Version
0.2.22 skips identical updates before waking Vulkan. The daily driver
still uses BGR24.

Save your work and run `./vulkan.sh --adaptive` on the primary display.
Follow the sudo and USB reconnection prompts. Play 1080p60 video on the LG
when asked to press Enter. Pause and resume when prompted, allowing four
seconds for each change. The 42-second session includes three ten-second
measurement windows. Use `./vulkan.sh --back` if interrupted.
