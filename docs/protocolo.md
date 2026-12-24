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
