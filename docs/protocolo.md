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
El módulo normal mantiene BGR24. La variante experimental usa otra dirección de entrada.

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

### Comparación con el USB32HDES de prueba

Ambos dispositivos se identifican como `0711:5601` con revisión `1010`.
La [documentación del protocolo T6](https://github.com/cyrozap/mct-usb-display-adapter-re/blob/master/doc/Protocol-T6.md)
describe las consultas de versión, memoria y conexión. La tabla conserva el
orden de los bytes recibidos.

| Consulta | USB32HDES local | Captura JPEG |
|---|---|---|
| Memoria indicada por 0x88 | 3a | 3a |
| Código de arranque B0/1 | 99280616 | 99280616 |
| Imagen de firmware B0/2 | 01140917 | 01020622 |
| B1, bytes 68 a 83 | 0100000000000000081e700000000000 | 0100000003000000081e7000011e3004 |
| Conexión 0x87, salidas 0 y 1 | 01 00 | 00 01 |

La lectura 0x3a equivale a 58 MB según la interpretación del protocolo.
No demuestra cuánta memoria física es accesible para comandos. Los bits de B1
siguen sin identificar. El estado de conexión indica dónde había monitor
cuando se hizo la consulta. No identifica las capacidades de cada salida.

El analizador reconstruye las 59 cabeceras de vídeo, el relleno y las 131
cabeceras de sesión utilizando los JPEG originales. Comprueba la rotación de
tres direcciones Y y el avance del destino desde 0x03000000. El campo de
32 bits en el desplazamiento 20 de la sesión vale 1 en los 72 fragmentos
con continuación y 0 en los 59 finales. El controlador conserva el valor
anterior de ese campo en BGR24. La reconstrucción se limita a esta captura
y no escribe al dispositivo. El ensayo físico de la salida 0 se documenta al final.

### Windows con la salida 0 activa en otro modelo T6

El código base procede de [JingYenLoh/trigger6](https://github.com/JingYenLoh/trigger6).
El proyecto [cyrozap/mct-usb-display-adapter-re](https://github.com/cyrozap/mct-usb-display-adapter-re/tree/master/captures)
publicó una traza de Windows 10 del JUA365 con conexiones y desconexiones
sucesivas. El [análisis de y-chan](https://github.com/y-chan/trigger6/blob/main/docs/reverse-engineering-notes.md)
también documenta el uso de JPEG en esta familia.

Para reproducir la comparación desde la raíz del repositorio en Bash, con
Python 3, curl y djpeg instalados, ejecuta lo siguiente.

```bash
name=trace-JUA365-20230820T2157-win10-plug-in-dongle-with-all-ports-disconnected-then-plug-1080p-then-plug-4k-then-unplug-1080p-then-unplug-4k.pcapng.gz
url="https://raw.githubusercontent.com/cyrozap/mct-usb-display-adapter-re/master/captures/$name"
(
  set -eu
  dir=$(mktemp -d)
  curl -fL "$url" -o "$dir/jua365.gz"
  echo "a644b54267a8017731e8f9b49393c2bae83f45c9ec13e00f9549de557a7d5eb8  $dir/jua365.gz" | sha256sum -c -
  python3 tools/inspect_capture.py --timeline "$dir/jua365.gz" --decoder djpeg
)
```

El analizador lee PCAPNG usbmon en little-endian con descriptor USB
0711:5601 y endpoint de salida 2. Agrupa por las órdenes de habilitación
0x03 observadas al iniciar cada paquete. Si ambas salidas están activas,
el grupo 0+1 no atribuye el paquete a un conector concreto.

| Salidas habilitadas | Comando | Formato | Paquetes | Reconstrucciones exactas |
|---|---|---|---:|---:|
| 0 | 3 | JPEG | 11 | 11 |
| 0 | 7 | JPEG | 2 | 2 |
| 1 | 4 | JPEG | 74 | 73 |
| 1 | 7 | JPEG | 13 | 13 |
| 0+1 | 3 | JPEG | 3 | 3 |
| 0+1 | 4 | JPEG | 9 | 5 |
| 0+1 | 3 | NV12 | 5 | Sin reconstrucción |

En la fase de salida 0 a 1920 × 1080, los 11 paquetes completos suman
2 448 032 bytes. Los mismos 11 cuadros en BGR24 ocuparían 68 428 800 bytes
solo en píxeles. La proporción depende del contenido. El cálculo excluye
el coste del codificador, las cabeceras USB y el tiempo de presentación.

La reconstrucción reutiliza el JPEG original, la secuencia, el paso de fila y
las direcciones de los planos del cuadro completo. Para regiones se usa el
cuadro anterior como referencia. En la secuencia 12 difiere la cabecera.
En las secuencias 99, 101, 103 y 104 hay bytes no nulos tras el fin del JPEG.
Los 112 JPEG se decodificaron con djpeg. Los resultados no verifican un
codificador nuevo ni el funcionamiento físico en el StarTech.

El JUA365 indica B0/1 `b9280616`, B0/2 `01130821` y B1[68:84]
`010000000700000002247000081ef004`. Difieren del adaptador local.
El comando 3 también aparece con NV12 y BGR24. Para identificar la
compresión hay que comprobar el formato y el contenido. El analizador
no reproduce la traza en el adaptador.

### Ensayo físico en el USB32HDES

El 23 de diciembre de 2026 se confirmó visualmente el patrón de ocho barras
en la salida 0 del USB32HDES 0711:5601, revisión 1010, firmware 01140917,
con Linux 6.18.70 y Niri. La variante `trigger6_jpeg` 0.2.8 envió el patrón
precodificado a 1920 × 1080 con JPEG baseline 4:2:0, comando 3, formato 13,
entrada 0x00800000 y planos Y y UV en 0x30 y 0x1fa430. El paquete ocupó
36 832 bytes contando la cabecera de vídeo y el relleno, antes de la
cabecera USB de sesión. El kernel volvió a enviar el escritorio BGR24 tras
dos segundos. El contador acumulado de errores USB seguía a cero después
de 2173 envíos BGR24 registrados desde la vinculación del módulo.

El patrón se codificó al compilar. La prueba confirma la decodificación
en el adaptador de un cuadro completo. Quedan pendientes la recepción de
cuadros consecutivos, los límites de cadencia y la medición del coste de
codificación en el equipo. Las barras tienen grandes zonas de color uniforme
y su tamaño comprimido no representa el de un vídeo de escritorio.

### Marcadores y respuestas por cuadro

`tools/inspect_capture.py --timeline` encuentra DRI=1 en los 59 JPEG de la
traza local y en los 112 JPEG de la traza JUA365. A 1920 × 1080 con 4:2:0
hay 120 × 68 unidades de codificación. Se observaron 8159 separadores de
reinicio en cada JPEG completo de la fase de salida 0 aislada del JUA365.

El endpoint 0x83 devuelve mensajes de 64 bytes. La palabra little-endian en
el desplazamiento 0 vale 4 y la del desplazamiento 12 coincide con el número
de secuencia en 59 de 59 JPEG locales y 103 de 112 JPEG del JUA365. En el
tramo de salida 0 aislada se observaron los números 105 a 117. La correlación
no demuestra presentación física ni identifica por sí sola la causa de la
corrupción observada en la versión 0.2.9.

La variante de diagnóstico reutiliza el plano de destino del patrón conocido
en 0x30. Guarda las tres entradas una a continuación de la otra desde 8 MiB.
Ninguna se reutiliza durante el ensayo. Los paquetes tienen 36832, 85984 y
481248 bytes con las herramientas del flake. Se comprueba que juntos caben
en 1 MiB. Cada paso espera una respuesta coincidente antes de avanzar. La
espera es limitada para evitar bloquear las actualizaciones indefinidamente.

En la ejecución física de la 0.2.10 sobre el USB32HDES, el contador
`jpeg_steps` pasó de `0 0 0` a `1 1 0` y finalmente a `3 3 1`. El dispositivo
devolvió las tres secuencias solicitadas, incluida la imagen con cinco
fragmentos. Se completó el reenvío BGR24 y los cinco segundos siguientes
transcurrieron sin errores USB. Estos contadores miden el protocolo. Para
evaluar calidad visual hace falta observar los patrones en el monitor.

El usuario confirmó que los tres patrones se vieron correctamente y que el
escritorio recuperó el movimiento normal. Una muestra posterior de diez
segundos registró 254 envíos BGR24 y cero errores. Este ensayo valida una
imagen de cinco fragmentos y el retorno a BGR24 en esta unidad. No aísla la
causa del fallo de la 0.2.9, porque también cambiaron la cadencia, el destino
de los planos y la ubicación de los comandos.

### 0.2.11 · Prueba con una sola imagen pendiente

El controlador `trigger6_ack30` conserva el plano Y en 0x30 y el plano UV en
0x1fa430. Sitúa los paquetes consecutivos entre 8 y 9 MiB y vuelve al inicio
si el siguiente no cabe. Espera el evento correspondiente a la secuencia
antes de reutilizar esa memoria. Permite actualizar la copia BGR en RAM
mientras espera. El compresor usa libjpeg-turbo con muestreo 4:2:0, calidad
82 y `TJPARAM_RESTARTBLOCKS=1`. La prueba local recorre 360 secuencias con
un patrón de varios fragmentos y comprueba el retorno al inicio del búfer.

El atributo `jpeg_stats` acumula los envíos JPEG completados por USB, las
respuestas coincidentes y los reenvíos BGR24 completados al salir de JPEG.
El recuento de JPEG en `transfer_stats` se incrementa tras la respuesta.

En la primera prueba a 30 envíos/s como máximo se recibieron 172 respuestas
para 172 JPEG durante aproximadamente 12 segundos, unos 14,3 por segundo.
El contador de restauraciones BGR24 pasó a 1. En cuatro segundos de vídeo
posteriores se midieron 26–27 envíos BGR24 por segundo sin errores USB.
La espera de la respuesta y la compresión están en serie en esta versión.

Durante JPEG se vio una línea de barras de colores en la barra de estado.
No se registraron errores USB. La compresión tardó 33,35 ms por cuadro y
la llamada de escritura otros 33,80 ms en promedio. Esta última incluye
copias, bloqueos, envío y espera de respuesta. A ese ritmo, ambas operaciones
en serie ya consumen más del doble de los 33,33 ms disponibles a 30 Hz.

### 0.2.12 · Separación de los planos de salida

En la 0.2.11, Y empezaba en la dirección de la cabecera BGR24. Ambos modos
se alternan, así que la coincidencia por sí sola no demuestra una colisión.
Para probar si influye en la línea de colores, `trigger6_plane30` deja la
entrada JPEG entre 8 y 9 MiB y mueve Y a `0x900030` y UV a `0xafa430`.
Conserva una imagen pendiente, la calidad y el límite de envíos de la 0.2.11.

El atributo `jpeg_times` acumula tres tiempos en nanosegundos por respuesta
válida. El primero cubre la preparación de fragmentos y el envío USB hasta
su finalización. El segundo mide la espera del evento de secuencia y el
tercero el tiempo hasta recuperar el bloqueo del controlador. El script
divide las diferencias de los contadores por el número de respuestas
nuevas. El evento por sí solo no confirma que el monitor haya presentado
un cuadro íntegro.

La primera ejecución en el LG registró 251 envíos, 251 respuestas y una
restauración BGR24. Por respuesta se midieron 1,01 ms de preparación y
envío, 11,47 ms de espera del evento y 6,10 ms para recuperar el bloqueo.
En los tres segundos muestreados después de la prueba se observaron
26–27 envíos BGR24 por segundo sin errores USB.

La tasa durante los 12 s de JPEG fue de 20,9 respuestas/s. El codificador
tardó 20,71 ms por cuadro y la escritura síncrona 22,01 ms, incluidos los
tres intervalos anteriores. El script midió 28–32 envíos/s inmediatamente
después del retorno a BGR24. Las diferencias de tiempo de compresión entre
las dos pruebas impiden atribuir la mejora de tasa al cambio de dirección.

La línea de barras de colores volvió a aparecer durante JPEG y desapareció
al volver a BGR24. Separar las direcciones de destino no resolvió el defecto.
Queda por comprobar si el chip actualiza un plano mientras lo está mostrando.

### Cursor independiente del cuadro de vídeo

La [descripción del protocolo T6 de cyrozap](https://github.com/cyrozap/mct-usb-display-adapter-re/blob/master/doc/Protocol-T6.md)
identifica tres peticiones de control de tipo 0x40. La captura
`captures/mctt6.pcapng` contiene otras tres con el mismo patrón en la salida 1.

| Operación | Salida 0 según cyrozap | Salida 1 observada | wValue | wIndex |
| --- | --- | --- | --- | --- |
| Cargar | 0x10 | 0x11 | ranura 5 | desplazamiento en bytes |
| Visibilidad | 0x05 | 0x07 | ranura 5 | 1 visible, 0 oculto |
| Posición | 0x04 | 0x06 | x | y |

En la captura hay 32 transferencias de 512 bytes y una de 8 bytes. Los
primeros ocho bytes son `01 00 40 00 40 00 00 01`. Siguen 64 × 64 píxeles
de cuatro bytes con forma de flecha. El orden de los canales de color aún
requiere comprobación. Se muestra la ranura 5, se envía dos veces (28, 505)
y se oculta. La traza JUA365 analizada arriba no contiene estas peticiones.

La prueba para la salida 0 emplea una cruz monocroma propia. Tras cargarla
envía 180 posiciones sin datos de píxeles. No reclama la interfaz ni envía
paquetes de vídeo. Los envíos de escritorio que contabiliza proceden del
módulo DRM que sigue activo. La prueba no mide por sí sola el ahorro de CPU.
Para comprobar la integración con el compositor habrá que comparar el mismo
movimiento de ratón con y sin plano de cursor DRM.

Las dos trazas y la descripción del protocolo no permiten identificar una
operación de copia entre regiones de memoria (BitBLT) ni de relleno sólido.
Los rectángulos JPEG del comando 7 sí contienen píxeles nuevos. Tampoco se
puede deducir la existencia de un motor 2D general del tamaño de la memoria.

El usuario confirmó que la cruz independiente se vio en la salida 0 de su
USB32HDES. Esto confirma la superposición por hardware para ese patrón.

### 0.2.13 · Plano de cursor experimental

El paquete `cursor-module` registra un plano DRM de tipo CURSOR, lineal,
ARGB8888, de hasta 64 × 64. Conserva en memoria una copia de los últimos
píxeles cargados. Si la imagen visible cambia, vuelve a cargar la ranura 5.
Utiliza las coordenadas recortadas por DRM para evitar posiciones negativas.
El formato de la prueba monocroma aún deja abierto el orden de rojo y azul.

El controlador distingue las actualizaciones que solo incluyen el cursor
antes de que el auxiliar de KMS añada el plano primario. Omite su envío si
el cuadro anterior sigue válido, la salida sigue activa y no hay cambio de
modo ni error de transferencia. Si el compositor dibuja el cursor en el
plano primario, se mantiene la ruta de vídeo habitual.

El atributo `cursor_stats` cuenta cargas de forma, órdenes de posición,
ocultaciones y actualizaciones fallidas. Los bytes de control del cursor
no forman parte de `transfer_stats`. La comparación de energía usa el
procesador completo y la carga global de CPU. Repite el movimiento sobre
un fondo estático y evita los bordes para reducir las recargas por recorte.

Primera comparación en HDMI-A-35 con el cursor de Niri. La referencia se
tomó antes de reconectar, con la 0.2.12 en BGR24. Cada muestra duró 10,1 s.

| Ruta | CPU global | Potencia del procesador | Envíos de vídeo/s | MB/s de vídeo |
| --- | ---: | ---: | ---: | ---: |
| Cursor compuesto | 11,2 % | 7,48 W | 56,7 | 352,8 |
| Plano de cursor | 13,8 % | 7,32 W | 33,9 | 211,1 |

Niri produjo 15 cargas, 291 posiciones y 2 ocultaciones sin errores del
cursor ni de vídeo. En cuatro intervalos consecutivos de aproximadamente
un segundo, las posiciones pasaron de 142 a 323 y los cuadros de 283 a
464. Los 181 movimientos coincidieron en número con 181 envíos de vídeo
sin nuevas cargas de forma. Hay que determinar qué píxeles cambiaron en
el plano primario. El movimiento fue manual y las muestras se tomaron
antes y después de reconectar. Una sola comparación no establece un
ahorro energético ni una reducción del uso de CPU.

Tras la primera prueba de movimiento se notificó un defecto visual en el puntero del LG. Los contadores USB no detectan fallos de representación.

### Evaluación de la imagen completa en 32 bits

El controlador para otro modelo T6 define [BGRX como formato 8](https://github.com/ramifriedman/mct-t6-linux/blob/master/kernel/trigger6.h)
y [lo usa tanto en origen como en destino](https://github.com/ramifriedman/mct-t6-linux/blob/master/kernel/trigger6_drv.c).
Su compatibilidad con este USB32HDES queda por probar. Para XRGB8888 lineal
en little endian, una copia por filas puede evitar la conversión a BGR24.
XBGR8888 tiene otro orden de canales. Hay que respetar el paso de fila del
origen y verificar los colores antes de medir rendimiento.

| 1920 × 1080 | Bytes de píxeles | MB/s a 30 cuadros/s | MB/s a 60 cuadros/s |
| --- | ---: | ---: | ---: |
| BGR24 | 6 220 800 | 186,6 | 373,2 |
| BGRX | 8 294 400 | 248,8 | 497,7 |

Los cálculos excluyen cabeceras y sobrecarga USB. Esta vía ahorraría la
conversión cuando el formato sea compatible. La composición del escritorio
seguiría a cargo del equipo. La 0.2.13 continúa usando BGR24.

### 0.2.14 · Comparación RGB32 y recarga del cursor

El módulo separado `trigger6_rgb32` arranca en BGR24. El parámetro `rgb32`
selecciona el formato 8 para la siguiente actualización del escritorio
a 1920 × 1080. En cada transición espera a que terminen los envíos USB,
reconstruye las franjas y vuelve a leer todos los píxeles. En 32 bits cada
franja contiene hasta 13 filas de 7680 bytes. Se usan 84 franjas, incluida
la última de una sola fila. La cabecera de vídeo mide 48 bytes y su campo
de longitud de imagen vale 8 294 400. Las escrituras parciales se desactivan
en este formato. La prueba no usa JPEG.

El atributo `rgb32_stats` muestra bytes por píxel del búfer preparado y los
acumulados de cuadros de 32 bits enviados por copia directa y por intercambio
de canales. Ambos conservan una copia en memoria del equipo. La tasa de
envíos y los tiempos de preparación miden trabajo del controlador. No indican
por sí mismos qué imágenes se mostraron correctamente en el monitor.

El usuario observó que la forma del cursor podía cambiar al volver a entrar
en la pantalla. En esta variante se oculta la ranura antes de actualizar
su contenido y se recarga al volver a mostrarse, incluso con una figura
idéntica a la anterior. El cambio también se aplica en la fase BGR24.

En la prueba de la 0.2.14 en HDMI-A-37 el usuario confirmó la flecha correcta
tras varias entradas y salidas, y vídeo con colores correctos en RGB32.
No se registraron errores USB. El controlador contó 325 cuadros RGB32 desde
la activación, incluidas 304 copias directas durante el intervalo del script
y ningún intercambio de canales. El intervalo de energía es algo más corto
que el de los contadores del controlador.

| Ruta | kpx preparados/cuadro | Preparación | Espera USB | Envíos/s | MB/s | CPU global | Potencia del procesador |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| BGR24 | 560,9 | 11,16 ms | 6,98 ms | 33,6 | 209,3 | 45,5 % | 9,96 W |
| RGB32 | 566,1 | 12,99 ms | 14,10 ms | 29,8 | 246,9 | 44,4 % | 9,88 W |

El cociente entre potencia del procesador y envíos por segundo fue de
0,296 J por envío en BGR24 y 0,332 J en RGB32. Incluye la reproducción
del vídeo, el compositor y el resto de la carga del procesador. La pequeña
diferencia de potencia en una sola ejecución con distinta tasa de envío
no permite concluir que RGB32 ahorre energía. Se conserva BGR24.

### 0.2.15 · Módulo principal para NixOS

El módulo `trigger6` combina BGR24 con la recarga del cursor probada en la
0.2.14. La opción `hardware.trigger6.hardwareCursor` selecciona durante la
compilación si se registra ese plano. Ambas variantes conservan el nombre
`trigger6.ko` y el alias USB de la interfaz de pantalla.

Antes, comparar píxeles requería habilitar las escrituras por filas. Ahora,
con `skip_unchanged=1`, el controlador también compara los bytes BGR24 de
las regiones indicadas por DRM en modo de cuadro completo. Solo lo hace
con una copia válida y espacio auxiliar disponible, por debajo de 131072
píxeles. Una diferencia de un solo byte basta para enviar el cuadro entero
cuando `partial=0`. El primer cuadro, los cambios de modo y la recuperación
de errores USB requieren volver a llenar la copia. La comparación tiene
coste de CPU y no garantiza un ahorro en todas las cargas.

`python3 tools/monitor.py --seconds 10` muestra las posiciones de cursor y
las omisiones por intervalo. `skipped_frames` cuenta las actualizaciones
descartadas tras comparar píxeles. Una actualización exclusiva del plano de
cursor puede evitar la preparación del cuadro sin incrementar ese contador.

### 0.2.17 · Patrones NV12 y rotación de tres búferes

En la traza de Windows del JUA365 descrita arriba, el analizador
`python3 tools/inspect_capture.py --timeline ruta.pcapng.gz` valida cinco
cabeceras NV12 completas. Las secuencias 94, 96, 98, 100 y 102 tienen eventos
de tipo 4 con el mismo número. Usan comando 3, formato de origen y destino
6, pasos de 3840 bytes y 2160 filas de luminancia. Las direcciones de
sesión siguen el orden 0, 0xc55560, 0x18aaac0, 0, 0xc55560. Los dos
conectores estaban habilitados. El analizador comprueba los campos y los
tamaños, sin reconstruir los píxeles originales a partir de RGB.

La implementación de [ramifriedman](https://github.com/ramifriedman/mct-t6-linux/blob/master/kernel/trigger6_drv.c)
rota tres posiciones para NV12 en la salida secundaria. Para el USB32HDES
se toma la cabecera de Windows, incluida la segunda copia de la dirección
Y en el desplazamiento 28. La prueba usa la salida 0 y escala el formato a
1920 × 1080. Las bases de 0, 4 y 8 MiB dejan los tres cuadros por debajo de
12 MiB. En cada base hay 48 bytes de cabecera, 2 073 600 de Y y 1 036 800 de
UV intercalados. Las direcciones de la traza 4K no se escriben en el StarTech.

`trigger6_nv12` reutiliza el mecanismo de patrones fijos y los controles de
identidad del ensayo JPEG. Los nombres de sysfs `jpeg_trial` y `jpeg_steps`
se conservan para el módulo de prueba. El contenido transmitido es NV12
sin JPEG. El módulo espera a que termine cada envío y llegue la respuesta
con la misma secuencia. Mantiene el patrón 1,2 segundos antes del siguiente.
Se ensayan grises, barras de color, barras invertidas y una franja blanca
sobre las barras al reutilizar la primera posición. Después se intenta
restaurar el cuadro BGR24 del escritorio. La primera y segunda posiciones
se solapan con la memoria del modo BGR24, que permanece pausado durante el
ensayo. El controlador conserva su copia en el equipo.

Esta secuencia comprueba la selección de direcciones con un solo cuadro
pendiente. No demuestra presentación simultánea, sincronización vertical,
rendimiento en vídeo ni ahorro de energía. No necesita Vulkan ni una GPU
de una marca determinada.

#### Primer resultado y revisión 0.2.17.1

En HDMI-A-10, la 0.2.17 completó un envío NV12 y el usuario vio la escala
de grises. La lectura de la confirmación devolvió EPROTO. Al no validar
la secuencia, el controlador omitió las otras tres imágenes y completó una
restauración BGR24. El contador de errores de vídeo solo cubre el extremo
bulk. Puede permanecer a cero cuando falla el extremo de interrupción.
Después de reconectar, el kernel confirmó la 0.2.15 en HDMI-A-11.

El analizador correlaciona el identificador USB de cada lectura del extremo
0x83 con su finalización y la secuencia de vídeo. En Windows la lectura
empezó 57048, 188425, 246385, 124512 y 178918 microsegundos antes del
primer fragmento de las secuencias NV12 94, 96, 98, 100 y 102. Estos tiempos
no son demoras que el controlador deba introducir. Solo indican que ya había
una lectura pendiente. La traza por sí sola no explica el error del LG.

La revisión temporal `trigger6_nvack` inicia la lectura antes de enviar los
píxeles. Admite un reintento de lectura por EPROTO dentro de la ventana de
350 ms posterior al envío y exige tipo 4 y secuencia coincidente. Cancela la
lectura pendiente antes de liberar la memoria. Cambia el orden a colores,
grises, colores invertidos y colores con franja blanca. Mantiene visible el
patrón durante 1,2 s incluso cuando el envío termina y falla la respuesta.

En la segunda prueba, los contadores del módulo `trigger6_nvack` indicaron
cuatro envíos NV12, cuatro respuestas de secuencia y una restauración BGR24.
El registro del kernel no mostró reintentos por EPROTO. Tras reconectar se
verificó la 0.2.15 en HDMI-A-14 sin errores USB en la muestra posterior.
Una ejecución satisfactoria no aísla la causa del fallo anterior.

El usuario confirmó los cuatro patrones en HDMI-A-13, incluida la franja
blanca al regresar a la primera dirección. Queda validada la presentación
de patrones NV12 a 1080p con rotación 0, 4, 8, 0 MiB en esta unidad.

### Flujo NV12 experimental 0.2.18

El nodo privado `/dev/trigger6-vk` exige CAP_SYS_ADMIN y apertura exclusiva.
Cada lectura entrega un cuadro BGR24 de 6 220 800 bytes. La escritura
siguiente acepta exactamente 3 110 400 bytes de píxeles. El kernel construye
la cabecera, elige la dirección entre tres espacios de 4 MiB, reutiliza
31 pares de URB y espera el evento de secuencia en 0x83. Solo hay un cuadro
pendiente. Los contadores de envío, respuesta y restauración reutilizan el
atributo `jpeg_stats` del puente experimental. El flujo usa NV12 sin JPEG.

El shader procesa bloques de 4 × 2 píxeles en enteros con matriz BT.601
de rango limitado. El submuestreo 4:2:0 promedia cada grupo de 2 × 2 antes
de redondear. La coincidencia con la referencia en CPU comprueba el cálculo,
pero la interpretación de la matriz por el adaptador y la legibilidad del
texto requieren inspección visual.

En dos ejecuciones sintéticas de 60 cuadros con RADV en Vega 8, el tiempo
medio por cuadro fue 2,55 y 3,47 ms, incluidas copias de entrada y salida.
La medición excluye el trabajo de DRM, los canales entre procesos y USB.
El límite de 30 envíos/s se aplica solo a NV12. Un descenso de vatios puede
deberse a menos cuadros procesados. Para comparar a igualdad de trabajo
hay que controlar también la cadencia y la escena.

#### Primera prueba de vídeo continuo en el USB32HDES

NixOS, Linux 6.18.70, Niri, Vega 8 con RADV, 1080p y USB a 5 Gb/s.
Ambas ventanas de 10,1 s corresponden al módulo experimental 0.2.18.
La referencia BGR24 se midió antes de activar el puente Vulkan.

| Modo | CPU global | Potencia del paquete | Envíos/s | MB/s USB | J del paquete por envío |
| --- | ---: | ---: | ---: | ---: | ---: |
| BGR24 | 51,7 % | 8,62 W | 38,6 | 240,1 | 0,223 |
| Vulkan NV12 | 69,3 % | 11,36 W | 24,0 | 74,8 | 0,473 |

El vídeo se vio normal. En el ensayo completo hubo 282 envíos NV12 y
282 respuestas, sin errores USB en las ventanas medidas. El controlador
restauró BGR24 una vez. Tras reconectar, el módulo de NixOS quedó activo
en HDMI-A-17. La prueba sintética previa midió 3,03 ms por cuadro.

La energía por envío se estima dividiendo vatios entre envíos/s. Incluye
otras cargas del paquete y excluye el consumo directo del adaptador.
NV12 reduce a la mitad los bytes por cuadro. La caída del 68,8 % en MB/s
incluye la menor cadencia. Los contadores no miden cuadros presentados.

En esta revisión, trigger6_convert_frame prepara BGR24 antes de comprobar
dev->streaming. El puente copia ese cuadro al proceso auxiliar y lo pasa al
conversor por una tubería. Conviene medir una ruta desde el formato original
de DRM a NV12 y comparar con una escena repetible a la misma cadencia.

#### 0.2.19 · Prueba de formato DRM de 32 bits

El módulo de prueba se llama `trigger6_rawvk`. Durante la sesión captura
los píxeles de la vista DRM ya mapeada mientras el plano sigue siendo
válido. Copia el primer cuadro completo, después los rectángulos dañados
y de nuevo el cuadro completo si cambia el orden de canales. Al cerrar
reconstruye BGR24 desde la última copia antes de enviar el escritorio.

El nodo privado `/dev/trigger6-rawvk` exige CAP_SYS_ADMIN para abrir,
leer y escribir. Una lectura entrega 8 294 400 bytes de píxeles seguidos
por un byte que indica si el shader debe intercambiar rojo y azul.
Un memfd de tamaño fijo contiene esa entrada y, tras la conversión,
3 110 400 bytes de salida NV12 en la misma posición. El socket local
solo intercambia avisos de un byte. El proceso Vulkan se ejecuta con el
usuario del escritorio y el auxiliar privilegiado termina tras la prueba.

`snapshot_stats` registra actualizaciones capturadas, cuántas llegaron
como objetos GEM importados y nanosegundos acumulados de acceso y copia.
Una importación en DRM no implica que Vulkan importe el mismo DMA-BUF.
El experimento sigue haciendo copias en RAM. El dato permite decidir
si merece la pena investigar la importación directa con sincronización
explícita. Los tiempos de captura y conversión pueden solaparse.

#### Resultado 0.2.19 y prueba 0.2.20

En la misma ejecución a 1080p, el usuario observó vídeo lento en NV12.
El adaptador respondió a 106 de 106 envíos durante la prueba completa.
Se registró una restauración BGR24 y el sistema volvió a HDMI-A-20.

| Ventana de 10,1 s | CPU global | Potencia del paquete | Envíos/s | MB/s USB | J del paquete por envío |
| --- | ---: | ---: | ---: | ---: | ---: |
| BGR24 | 71,6 % | 10,49 W | 35,9 | 223,1 | 0,292 |
| NV12 | 59,3 % | 9,49 W | 9,2 | 28,8 | 1,032 |

Las 167 actualizaciones DRM usaron objetos GEM importados. El acceso y
la copia en un solo hilo ocuparon 64,22 ms por actualización en promedio.
La conversión y la comunicación con Vulkan ocuparon 4,19 ms por envío.
Los 70,03 ms de escritura incluían la espera del bloqueo compartido con
la copia, la preparación de los paquetes, el envío y la respuesta. No se
puede deducir la latencia del adaptador por separado con esa medición.

La 0.2.20 usa hasta cuatro trabajadores para copiar franjas independientes
con `drm_memcpy_from_wc`. Amplía cada región horizontal a múltiplos de
16 píxeles dentro de la fila. Respeta el paso de fila del framebuffer y
agrupa filas completas contiguas. Mantiene el mismo límite de 30 envíos/s.
En esta variante `jpeg_times` contiene nanosegundos acumulados de preparación
y envío con respuesta, un campo reservado a cero y la espera de `trial_lock`
en escrituras exitosas. La medición del auxiliar incluye también el traslado
de NV12 al kernel. El acceso a DMA-BUF sigue mediado por la CPU.

#### Resultado 0.2.20 y transiciones de formato

En el USB32HDES a 1080p, la reproducción NV12 alcanzó el límite práctico de
30 envíos/s. El usuario observó un pequeño artefacto al inicio y al final de
la medición, sin congelaciones. Hubo 359 respuestas a 359 envíos, una
restauración y cero errores USB registrados en las dos ventanas de 10,1 s.

| Modo | CPU global | Potencia del paquete | Envíos/s | MB/s USB | J del paquete por envío |
| --- | ---: | ---: | ---: | ---: | ---: |
| BGR24 | 67,3 % | 10,07 W | 37,2 | 231,4 | 0,271 |
| NV12 | 54,7 % | 12,04 W | 29,8 | 92,7 | 0,404 |

Las 719 actualizaciones llegaron por DMA-BUF. El acceso y la copia
promediaron 0,81 ms por actualización. La espera del bloqueo en escritura
fue 0,06 ms por envío, la preparación USB con respuesta 9,22 ms y Vulkan
con comunicación entre procesos 4,48 ms. El paquete consumió 1,97 W más
en NV12. Las mediciones incluyen otras cargas y las cadencias son distintas.

La 0.2.20 empezó en la base de 0 MiB y terminó en la de 4 MiB
(índice 358 módulo 3 igual a 1). Ambas regiones se solapan con BGR24.
La pausa de las escrituras BGR24 no garantiza que el adaptador haya
dejado de leer ese cuadro. Es una causa posible de los artefactos.

#### 0.2.21 · Regiones independientes para el flujo Vulkan

| Contenido | Primer byte | Fin exclusivo |
| --- | ---: | ---: |
| BGR24 con cabecera | 48 | 6 220 896 |
| NV12 A con cabecera | 6 291 456 | 9 401 904 |
| NV12 B con cabecera | 9 437 184 | 12 547 632 |
| NV12 C con cabecera | 12 582 912 | 15 693 360 |

Las tres bases están en 6, 9 y 12 MiB. Cada espacio deja 35 280 bytes
libres tras el paquete. La prueba de memoria simula los envíos por fragmentos
y la vuelta a BGR24 en ambas direcciones. La prueba independiente de patrones
0.2.17.1 conserva sus direcciones originales. En la prueba física de la
0.2.21 con el USB32HDES y el LG, el usuario confirmó que no vio artefactos
al entrar en NV12 ni al regresar a BGR24. El resultado es compatible con
la hipótesis del solapamiento. Tras la prueba se verificó que el dispositivo
estaba asociado a `trigger6` y su contador de errores USB marcaba cero.
La 0.2.21 queda como referencia visual para futuras mediciones.

#### Medición 0.2.21 a 1080p · Vega 8, RADV y USB a 5 Gb/s

| Modo | CPU global | Potencia del paquete | Envíos/s | MB/s USB | J del paquete por envío |
| --- | ---: | ---: | ---: | ---: | ---: |
| BGR24 | 50,0 % | 9,98 W | 35,7 | 222,0 | 0,280 |
| NV12 con límite de 30 | 29,6 % | 9,75 W | 29,9 | 93,1 | 0,326 |

En las dos ventanas de 10,1 s se registraron cero errores USB. Hubo 360
respuestas de 360 envíos y una restauración en toda la fase NV12. Las 720
actualizaciones DRM llegaron por DMA-BUF. El acceso y la copia promediaron
0,61 ms por actualización. La espera del bloqueo fue 0,07 ms por envío.
El tiempo medio del proceso auxiliar fue 1,79 ms para obtener el cuadro,
4,13 ms para Vulkan y comunicación y 9,98 ms para escribir y recibir la
respuesta. Los 9,16 ms de preparación USB y respuesta del kernel ya están
incluidos en la escritura. La suma de las tres fases da 15,90 ms. El margen
medio teórico a 60 Hz es 0,77 ms antes de considerar variabilidad y pausas.

La prueba opcional `./vulkan.sh --live60` conserva el módulo 0.2.21 y
compara NV12 a 30 y 60 envíos/s, en ese orden. Cada sesión dura hasta 12 s
y mide potencia durante 10 s tras la primera respuesta. Se restaura BGR24
entre sesiones. El percentil 95 y la mediana describen intervalos entre
escrituras completadas con respuesta. El umbral de 25 ms sirve para la fase
de 60, pues en la de 30 el intervalo esperado ya es 33,33 ms. El límite
no fuerza actualizaciones si el escritorio permanece estático. Para evaluar
eficiencia conviene repetir la misma escena y comparar potencia y julios por
envío. Las respuestas USB no demuestran que el monitor presente cuadros
distintos ni miden el consumo eléctrico del adaptador.

#### 0.2.21 · Comparación NV12 a 30 y 60 en HDMI-A-28

| Límite | Envíos/s | CPU global | W del paquete | MB/s USB | J del paquete por envío | Mediana ACK | p95 ACK |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 30 | 29,9 | 36,8 % | 10,95 | 92,9 | 0,366 | 34,00 ms | 36,67 ms |
| 60 | 58,5 | 41,1 % | 11,94 | 182,0 | 0,204 | 17,14 ms | 20,03 ms |

Las ventanas de energía duraron 10 s. El cambio de límite sumó 0,99 W
al promedio del paquete y redujo el cociente W/(envíos/s) un 44,3 %.
Las sesiones completas tuvieron 359/359 y 701/701 respuestas, una
restauración cada una y cero errores USB en las ventanas. Ninguno de los
700 intervalos del segundo ensayo superó 25 ms. El usuario vio el vídeo
correctamente. Al volver a NixOS se seleccionó HDMI-A-29. Los resultados
son de esta máquina y no garantizan 60 presentaciones distintas por segundo.

#### 0.2.22 · Supresión de actualizaciones repetidas

La prueba `--adaptive` mantiene abierta una sesión NV12 durante 42 s.
Cada trabajador copia desde la vista DRM a memoria temporal y compara
los bytes con la última copia. Tras detectar una diferencia puede copiar
directamente el resto de sus zonas. Si todos los trabajadores encuentran
datos idénticos, la generación permanece intacta y el contador
`skipped_frames` aumenta. Una imagen pendiente sigue disponible para
el lector. El primer cuadro y los cambios de orden de canales fuerzan
la actualización. Si falta memoria temporal, se conserva el envío.

A 60, el temporizador conserva el calendario de envíos ante pequeños
retrasos y lo reinicia al perder un periodo. Se conserva la espera de una
respuesta por cuadro. Los intervalos de la sesión adaptativa incluyen la
pausa voluntaria. Para comparar la regularidad con vídeo continuo se usa
`--live60`. Los cambios de la barra de estado y de los controles pueden
producir envíos legítimos durante la pausa. Los vatios incluyen el coste
de reproducir vídeo y el resto de la actividad del paquete.

#### 0.2.22 · Resultado adaptativo en HDMI-A-7

| Ventana de 10 s | Envíos/s | CPU global | W del paquete | MB/s USB | Idénticas omitidas |
| --- | ---: | ---: | ---: | ---: | ---: |
| Vídeo | 59,3 | 20,3 % | 10,37 | 184,5 | 3 |
| Pausa | 1,1 | 2,3 % | 4,93 | 3,4 | 10 |
| Reanudación | 58,6 | 17,7 % | 9,94 | 182,2 | 6 |

Hubo 1 732 respuestas para 1 732 envíos, una restauración y cero errores
USB en las ventanas. De 1 786 actualizaciones, todas llegaron a DRM como
objetos importados. La copia promedió 0,74 ms y la preparación USB con
respuesta 9,21 ms. La mediana entre respuestas fue 16,02 ms y el percentil
95 fue 20,01 ms, incluida la pausa. Al terminar volvió a la 0.2.15 en
HDMI-A-8. La diferencia de potencia incluye la pausa del reproductor.
No permite atribuir el ahorro completo al controlador.

#### 0.2.23 · Integración opcional de NixOS

La opción Vulkan compila un único módulo con retorno a BGR24 y cursor
configurable. Omite la interfaz de escritura de patrones. El nodo de
servicio tiene modo 0600 y udev asigna su propiedad a trigger6-vk.
La unidad está vinculada al dispositivo. El servicio verifica el conversor
antes de abrir el nodo, espera a que exista una salida válida y no acumula
muestras de rendimiento en sesiones largas. El cierre del descriptor y el
temporizador del kernel permiten recuperar la caché BGR24.

Se comprobaron la compilación para 6.18.70, la evaluación de la unidad y
el intercambio de tres cuadros sintéticos con RADV en Vega 8. Se simuló
también la ausencia de Vulkan. Falta comprobar el arranque con udev, la
cuenta del servicio, la presentación física, la suspensión y la reconexión.
