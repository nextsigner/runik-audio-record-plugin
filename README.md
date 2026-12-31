# runik-audio-record-plugin

Plugin para [Runik](https://github.com/nextsigner/runik) que graba el micrófono y guarda el audio en
el dispositivo, como archivo WAV (mono, 16 bits, 44100 Hz: unos 5 MB por minuto). Desde la versión 1.1.0
también **mezcla varias pistas** y graba encima de ellas, para
[audio-mix](https://github.com/nextsigner/audio-mix). Runik lo carga en tiempo de ejecución: no va
dentro de la APK.

## Compilar

Con el **mismo Qt que Runik** (6.11.1) y los kits de Android:

```sh
git pull
sh compilar.sh        # 64 y 32 bits (o: sh compilar.sh 64)
git add lib
git commit -m "Plugin compilado"
git push
```

Si no encuentra Qt o el NDK:

```sh
QT=/ruta/a/Qt/6.11.1 ANDROID_NDK_ROOT=/ruta/al/ndk sh compilar.sh
```

Los `.so` compilados tienen que quedar subidos en `lib/`, porque de ahí los descarga Runik.

## Probar

Abrir `https://github.com/nextsigner/runik-audio-record-plugin` en Runik con **Actualizar**: carga el
plugin y muestra un grabador con los botones GRABAR y ESCUCHAR. Así también se **actualiza** el plugin
en el teléfono. Si ya se había usado la versión anterior, cerrar Runik y volver a abrirlo.

## Usarlo en una app

```qml
import QtQuick

Window {
    id: app
    visible: true
    property var grabador: null

    Component.onCompleted: {
        if (plugins.cargar("runik-audio-record-plugin")) { crear(); return }
        plugins.instalado.connect(function (nombre, ok, error) {
            if (nombre !== "runik-audio-record-plugin") return
            if (ok) crear(); else console.log(error)
        })
        plugins.instalar("runik-audio-record-plugin")
    }
    function crear() {
        grabador = Qt.createQmlObject("import runik.AudioRecord; AudioRecord { }", app)
        grabador.guardado.connect(function (archivo, ms) { console.log("Guardado:", archivo, ms) })
        grabador.fallo.connect(function (error) { console.log(error) })
    }

    MouseArea {
        anchors.fill: parent
        onClicked: app.grabador.grabando ? app.grabador.detener() : app.grabador.grabar()
    }
}
```

El `import` va dentro de `createQmlObject`, después de cargar el plugin: si está arriba del archivo,
la app no abre.

| Función | Para qué |
|---|---|
| `grabar()` | Empieza a grabar en `grabacion_<fecha>_<hora>.wav`. |
| `grabar("nombre")` | Lo mismo, en `nombre.wav` (o en una ruta completa). Si ya existe, lo reemplaza. |
| `detener()` | Termina y guarda. |

| Propiedad | Qué es |
|---|---|
| `carpeta` | Dónde se guarda. Al empezar es `Documents/Grabaciones`; se puede cambiar. |
| `archivo` | Ruta completa de la grabación actual, o de la última. |
| `grabando` | Verdadero mientras graba. |
| `duracion` | Milisegundos grabados. |
| `nivel` | Volumen del micrófono, de 0 a 1. |
| `error` | El último error, en texto. |

| Señal | Cuándo |
|---|---|
| `guardado(archivo, duracion)` | El archivo quedó guardado. |
| `fallo(error)` | No se pudo grabar, o la grabación se cortó sola (en ese caso también llega `guardado` con lo grabado hasta ahí). |

## Multipista

Varias pistas que suenan juntas sin correrse, y grabación de voces encima. Se crea igual, con
`import runik.AudioRecord; Multipista { }`. Todos los tiempos son milisegundos.

| Función | Para qué |
|---|---|
| `agregar(archivo, inicio, volumen)` | Suma una pista (mp3, wav, flac y, desde la 1.13.0, ogg, sea Vorbis u Opus; hasta 20 minutos). Devuelve su `id` y avisa con `cargada(id, duracion)` o `noCargada(id, error)`. |
| `formatos()` | Extensiones que se pueden agregar: `["mp3", "wav", "ogg", "opus", "flac"]`. Desde la 1.13.0. |
| `quitar(id)`, `limpiar()` | Saca una pista, o todas. |
| `mover(id, inicio)`, `volumen(id, valor)`, `silenciar(id, si)` | Cambian una pista, también mientras suena. Volumen de 0 a 4. |
| `recortar(id, desde, hasta)` | Solo suena esa parte del audio (`hasta` -1 = hasta el final). `inicio` sigue siendo el lugar del audio entero. No cambia el archivo. Desde la versión 1.2.0. |
| `salidas()` | Salidas de audio conectadas: `[{id, clave, tipo, texto}]`. `clave` (ej. `bluetooth8:JBL GO`) no cambia al reconectar; `id` sí. Desde la 1.3.0. |
| `salida` | `id` de la salida por donde suena (0 = la que elija Android). Si está sonando, pasa enseguida; grabando, vale para la próxima. Si se desconecta, vuelve a la normal. Desde la 1.3.0. |
| `microfonos()` | Micrófonos conectados, primero los del celular: `[{id, clave, tipo, texto}]`; `tipo` es `celular`, `auricular` o `usb`. Los Bluetooth no están. Desde la 1.10.0. |
| `microfono` | `clave` del micrófono a usar. Vacío = el del celular, aunque haya un auricular o un adaptador USB. Si el elegido no está conectado, también el del celular. Grabando, vale para la próxima. Desde la 1.10.0. |
| `microfonoEnUso()` | El que Android abrió de verdad (como en `microfonos()`), o vacío. Desde la 1.10.0. |
| `conectarMicrofono()` | En Runik Linux, va conectando el micrófono elegido si es el de un celular por USB, y avisa con `microfonoListo(ok, error)`. Con los demás, avisa enseguida. Si no se llama, se conecta al grabar. Desde la 1.15.0. |
| `esperandoMicrofono` | Se pidió grabar y falta que se conecte el celular: la grabación empieza sola. `detener()` la cancela. Desde la 1.15.0. |
| `efectos(id, reverb, eq, compresion)` | Efectos para voces, cada uno de 0 (apagado) a 5: reverberación (de una pieza chica a una sala grande), ecualización (saca graves que embarran, suma presencia y aire) y compresión (empareja lo fuerte y lo suave). Se preparan en otro hilo (`procesando` cuenta cuántos) y avisan con `procesada(id, duracion)`; la duración crece por la cola de la reverberación. No cambia el archivo. Desde la 1.5.0. |
| `efectosVoz(id, {reverb, eq, comp, afinacion, eses, puerta, doble})` | Lo mismo con todos los efectos, de 0 a 5: además **afinación** (lleva cada nota a la más cercana de las 12; 1 suave, 5 robótica), **quita eses**, **puerta** de ruido y **doble** (copias corridas, voz más gruesa en estéreo). Los que faltan, apagados. Desde la 1.6.0. Desde la 1.11.0 también **ruido** (cancelación de ruido parejo), **graves**, **medios** y **agudos** (3 dB por nivel), **coros**, **flanger** y **eco**; y la ecualización (`eq`) es más intensa: el 3 es lo que antes era el 5. |
| `listaLugares()` | Lugares para el efecto **ambiente** de `efectosVoz`: `{ambiente: 0 a 5, lugar: "catedral"}`. Son `bano`, `catedral`, `estadio`, `tunel`, `telefono`, `radio`, `agua` (bajo el agua) y `pared` (otra habitación). Desde la 1.12.0. |
| `efectosVoz(id, {ritmo: -50 a 50})` | Velocidad del audio, junto con los demás efectos y también para pistas estéreo: 0 normal, 50 una vez y media, -50 la mitad. No cambia el tono. `procesada` avisa la duración nueva; los tiempos de `recortar` y `onda` son los del audio ya cambiado. Se sabe si está con `listaEfectos().indexOf("ritmo") >= 0`. Desde la 1.14.0. |
| `listaEfectos()` | Nombres de los efectos de esta versión, en el orden en que se aplican. Desde la 1.11.0. |
| `monitor`, `volumenMonitor` | Monitor: lo que entra por el micrófono sale por los auriculares, también mientras se reproduce o se graba (no se graba si solo se monitorea). Volumen de 0 a 4. `nivel` muestra el micrófono. Desde la 1.8.0. |
| `unir(id1, id2, archivo)` | Une dos pistas en un WAV nuevo, cada una en su lugar, con su volumen, sus efectos y sus cortes. Avisa con `unida(archivo, inicio, ok)`. Desde la 1.9.0. |
| `reproducir()`, `pausar()`, `ir(posicion)` | Reproducción. |
| `grabar(archivo)` | Suena todo desde `posicion` y graba el micrófono. |
| `detener()` | Corta. Si grababa, guarda la voz, la suma como pista y avisa con `grabada(id, archivo, inicio, duracion)`. |
| `exportar(archivo)` | Guarda la mezcla: en MP3 de 192 kbps si el nombre termina en `.mp3` (desde la 1.4.0), si no en WAV estéreo. Avisa con `exportada(archivo, ok)`. |
| `exportarMp3(archivo, {autor, titulo, numero, album, genero, comentario})` | MP3 con esos datos (ID3v2.3), los que no estén vacíos. Desde la 1.7.0. |
| `onda(id, desde, hasta, cantidad)` | Picos de 0 a 1 para dibujar la onda. |

Propiedades: `reproduciendo`, `grabando`, `posicion`, `duracion`, `nivel` (micrófono), `cargando` (cuántas
pistas se están leyendo), `error` y `ajuste` (milisegundos extra que se adelanta lo grabado). Otras
señales: `terminada()` al llegar al final y `fallo(error)`.

Al grabar, mide el retraso de la salida y del micrófono con los tiempos que da AAudio, y lo descuenta: la
voz queda en el momento de la canción en que se cantó.

## Transferencia

Sube y baja archivos por HTTP sin cargarlos en QML:
`pedir(metodo, url, cabeceras, archivoASubir, archivoABajar)` devuelve un número de pedido, que llega en
`progreso(pedido, parte)` y `terminado(pedido, estado, cuerpo, error)`.

## Detalles

- La primera vez, Android pregunta si Runik puede usar el micrófono. Al aceptar, empieza a grabar.
- Android **silencia el micrófono** de las apps que no se ven: Runik tiene que quedar a la vista. Para
  que la pantalla no se apague, usar `dispositivo.pantallaEncendida = true`.
- Si Runik se cierra de golpe, se conserva lo grabado hasta el último segundo.
- Un archivo llega como máximo a 2000 MB (más de 6 horas): ahí se corta y se guarda.

## Runik Linux

También está compilado para Runik Linux (Alpine 3.24, `linux-x86_64`). Graba y reproduce con ALSA: `linux/aaudio` tiene las mismas funciones que AAudio, el sistema de sonido de Android.

Se compila dentro de Alpine 3.24 con `sh compilar_linux.sh`. No sirve para Ubuntu ni otras distribuciones con glibc.

### El micrófono de un celular por USB

Desde la 1.15.0, `Multipista` en Runik Linux también graba con el micrófono de un celular enchufado: aparece en
`microfonos()` con tipo `celular`, primero en la lista. Está en `linux/aaudio/celular_usb.cpp`: con `adb` pone en el
celular el servidor de [scrcpy](https://github.com/Genymobile/scrcpy) y lee de él el sonido sin comprimir. No abre ventana
ni usa el programa scrcpy, salvo para saber su versión. Hace falta:

- En el sistema, `apk add scrcpy android-tools`, y permiso para usar `/dev/bus/usb`.
- En el celular, Android 11 o más nuevo y la **depuración USB** activada.

El micrófono se suelta solo a los 3 minutos de no usarlo. La demora del USB se descuenta con un valor estimado (45 ms):
lo que falte se corrige con `ajuste`.

El celular entrega el sonido de a tandas. Desde la 1.15.1 el monitor guarda una reserva (`src/colchon.h`, 40 ms que crecen
solos si hace falta) para que no se oiga entrecortado: lo que se oye llega un poco más tarde. A la grabación no la cambia.

`sh linux/pruebas/probar.sh` prueba esa parte con un adb de mentira, sin celular.

## Licencias

Para leer mp3, wav y flac usa [dr_libs](https://github.com/mackron/dr_libs), de dominio público o MIT-0
(`dr_libs/LICENSE`). Para leer ogg, [stb_vorbis](https://github.com/nothings/stb), de dominio público o MIT, y
[opus](https://github.com/xiph/opus), BSD (`opus/COPYING`). Para cambiar el ritmo,
[Signalsmith Stretch](https://github.com/Signalsmith-Audio/signalsmith-stretch), MIT (`signalsmith/LICENSE`). Para escribir mp3 usa [shine](https://github.com/toots/shine), LGPL 2 (`shine/COPYING`).
