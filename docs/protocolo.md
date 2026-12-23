# Notas técnicas de Trigger 6

### Envío experimental por filas

Por defecto se mantiene la transferencia BGR24 completa. Para la salida 0 se
puede habilitar `hardware.trigger6.partial = true;` en el módulo de NixOS.
Con el módulo normal de trigger6 ya cargado, puedes cambiar la opción
sin descargar el controlador.

```bash
echo Y | sudo tee /sys/module/trigger6/parameters/partial
python3 tools/monitor.py --seconds 10
echo N | sudo tee /sys/module/trigger6/parameters/partial
```

Para comparar los dos modos con el mismo vídeo en ventana, ejecuta
`./compare.sh` con la opción parcial desactivada. Requiere sudo para cambiar
el parámetro del módulo y restaura el modo completo al salir. El cambio
afecta a todos los adaptadores del mismo módulo.

Con la versión 0.2.4, en una muestra de vídeo en ventana a 1080p se encolaron 83 actualizaciones
parciales y una completa. Los datos sumaron 313,2 MB frente a los 522,6 MB
que habrían requerido 84 imágenes completas. La reducción fue del 40 % para
esa muestra. No se midió una mejora reproducible en cuadros por segundo.

El primer cuadro, los cambios de resolución y la recuperación tras un fallo
usan una imagen completa. En la versión 0.2.6 el modo parcial se limita a
un máximo de tres franjas y a un octavo de la altura de la pantalla. Por
ejemplo, a 1080p cada franja tiene 17 filas y un puntero de 32 filas puede
atravesar tres franjas. Con cambios mayores se envía el búfer completo en
una sola sesión fragmentada. La conversión sigue limitada a las regiones
que cambiaron. Cada escritura parcial abarca filas enteras. El controlador conserva las
columnas sin cambios en sus búferes. Envía los píxeles a la dirección
`0x60 + y * ancho * 3` y por último la cabecera de 48 bytes a `0x30`.
Una aplicación a pantalla completa o varias regiones distantes pueden provocar
el envío de toda la imagen. La idea de escribir filas antes de presentar el
cuadro viene de [mct-t6-linux](https://github.com/ramifriedman/mct-t6-linux/blob/master/kernel/trigger6_drv.c),
que usa otro formato de píxel y otro mapa de memoria.

El atributo `transfer_stats` de la interfaz USB registra cuatro acumulados
desde la conexión del dispositivo. En orden son los cuadros encolados, el
subconjunto parcial, los bytes de datos y cabeceras de vídeo sin contar
cabeceras de sesión, y las finalizaciones USB con error o longitud inesperada.
Las herramientas prefieren estos contadores cuando existen. Con módulos
anteriores solo pueden estimar los envíos completos.

### Qué muestra la captura del repositorio

`python3 tools/inspect_capture.py` reensambla los fragmentos de vídeo de
`captures/mctt6.pcapng`. El analizador está limitado al bus 2, dispositivo 3,
endpoint 2 y formato usbmon de esa traza. La prueba del flake también ejecuta
`djpeg` con cada imagen sin guardarlas en disco.

Se observan 53 JPEG completos de 1360 × 768 (comando 4) y seis rectángulos
de 64 filas (comando 7). El comando 7 incluye las dimensiones en el byte 16,
los pasos de fila en el 20 y las direcciones Y y UV en los bytes 24 y 28.
Respecto al último cuadro completo, la diferencia Y es `y * pitch + x` y la
diferencia UV es `(y / 2) * pitch + x`. Ambas coinciden para las seis regiones.
La imagen 30 mide 224 × 64 y empieza en (128, 704).

La traza activa la salida 1 y la lectura USB 0x88 devuelve 0x3a. La dirección
inicial de comandos es 0x03000000, fuera de los 16 MB anunciados para el
[USB32HDES](https://media.startech.com/cms/pdfs/usb32hdes_datasheet.pdf).
El controlador no reproduce esas direcciones ni habilita JPEG en el adaptador.

### Cursor y vídeo en regiones separadas (0.2.5)

El controlador conserva hasta ocho rectángulos de daño independientes por
franja USB para la conversión a BGR24. Si llegan más, procesa las filas
afectadas a lo ancho de esa franja. En modo parcial omite las franjas
sin cambios. Si el compositor ya agrupó los cambios en un solo rectángulo,
el controlador no puede separar el movimiento del cursor del resto.

Con el módulo cargado, `./partial.sh` activa los envíos por filas y
`./full.sh` vuelve a cuadros completos. Ninguno sustituye el módulo activo.
En ambos modos la conversión respeta los rectángulos independientes.

El atributo `update_stats` contiene cinco acumulados por interfaz. Son el
número de actualizaciones encoladas, los píxeles convertidos contando
solapamientos y tres tiempos en nanosegundos. Esos tiempos miden la espera
del envío anterior, la conversión y la actualización total hasta encolar
el cuadro. El total incluye las dos primeras medidas. La transferencia USB
puede continuar después de ese instante. `python3 tools/monitor.py` calcula
los promedios por cuadro en intervalos de un segundo.
