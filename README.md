# runik-audio-record-plugin

Plugin para [Runik](https://github.com/nextsigner/runik) que graba el micrófono y guarda el audio en
el dispositivo, como archivo WAV (mono, 16 bits, 44100 Hz: unos 5 MB por minuto). Runik lo carga en
tiempo de ejecución: no va dentro de la APK.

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

## Detalles

- La primera vez, Android pregunta si Runik puede usar el micrófono. Al aceptar, empieza a grabar.
- Android **silencia el micrófono** de las apps que no se ven: Runik tiene que quedar a la vista. Para
  que la pantalla no se apague, usar `dispositivo.pantallaEncendida = true`.
- Si Runik se cierra de golpe, se conserva lo grabado hasta el último segundo.
- Un archivo llega como máximo a 2000 MB (más de 6 horas): ahí se corta y se guarda.
