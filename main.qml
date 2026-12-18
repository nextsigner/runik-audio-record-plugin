import QtQuick
import QtMultimedia

// Prueba del plugin para grabar el micrófono. Abrir este repositorio con Runik (Actualizar)
// descarga la última versión del plugin, lo carga y deja grabar, guardar y escuchar.
Window {
    id: app
    visible: true
    width: 540
    height: 960
    visibility: Qt.platform.os === 'android' ? Window.FullScreen : Window.Windowed
    title: "Grabador de audio"
    color: 'black'

    readonly property string nombrePlugin: "runik-audio-record-plugin"
    property int fs: Math.min(width, height) * 0.065
    property var grabador: null
    property string ultimo: ""       // último archivo guardado
    property string estado: "Cargando..."
    readonly property bool grabando: grabador !== null && grabador.grabando

    Component.onCompleted: Qt.callLater(cargar)

    function cargar() {
        if (typeof plugins === 'undefined') {
            estado = "Esta versión de Runik no carga plugins. Hay que instalar la APK nueva."
            return
        }
        if (!plugins.cargar(nombrePlugin)) {
            estado = plugins.error
            return
        }
        try {
            grabador = Qt.createQmlObject('import runik.AudioRecord; AudioRecord { }', app, 'grabador')
        } catch (e) {
            estado = "No se pudo crear AudioRecord: " + e
            return
        }
        grabador.guardado.connect(function (archivo, ms) {
            ultimo = archivo
            let aviso = grabador.error !== "" ? grabador.error + ". " : ""
            estado = aviso + "Guardado en " + archivo
            anunciar(aviso + "Grabación guardada, " + Math.round(ms / 1000) + " segundos")
        })
        grabador.fallo.connect(function (error) {
            estado = error
            anunciar(error)
        })
        estado = "Listo para grabar"
    }

    function anunciar(texto) {
        if (typeof accesibilidad !== 'undefined') accesibilidad.anunciar(texto)
    }

    function tiempo(ms) {
        let s = Math.floor(ms / 1000)
        let m = Math.floor(s / 60)
        return m + ":" + String(s % 60).padStart(2, "0")
    }

    function grabarODetener() {
        if (grabando) {
            grabador.detener()
        } else {
            reproductor.stop()
            grabador.grabar()
        }
    }

    // La pantalla no se apaga mientras se graba
    onGrabandoChanged: {
        if (typeof dispositivo !== 'undefined') dispositivo.pantallaEncendida = grabando
        if (grabando) estado = "Grabando"
    }

    // Android silencia el micrófono de las apps que no se ven: se guarda lo grabado
    Connections {
        target: Qt.application
        function onStateChanged() {
            if (Qt.application.state === Qt.ApplicationSuspended) {
                if (app.grabando) app.grabador.detener()
                reproductor.stop()
            }
        }
    }

    MediaPlayer {
        id: reproductor
        audioOutput: AudioOutput { }
        onErrorOccurred: function (error, texto) { app.estado = "No se pudo reproducir: " + texto }
    }

    component Boton: Rectangle {
        id: boton
        property string texto: ""
        signal tocado()
        width: parent ? parent.width : 100
        height: app.fs * 2.6
        radius: app.fs * 0.3
        color: zona.pressed ? 'white' : 'black'
        border.color: 'white'
        border.width: 2
        opacity: enabled ? 1 : 0.4
        Text {
            anchors.centerIn: parent
            text: boton.texto
            color: zona.pressed ? 'black' : 'white'
            font.pixelSize: app.fs
            font.bold: true
            Accessible.ignored: true
        }
        MouseArea {
            id: zona
            anchors.fill: parent
            onClicked: boton.tocado()
        }
        Accessible.role: Accessible.Button
        Accessible.name: texto
        Accessible.focusable: true
        Accessible.onPressAction: if (boton.enabled) boton.tocado()
    }

    Column {
        anchors.centerIn: parent
        width: Math.min(parent.width - app.fs * 2, app.fs * 16)
        spacing: app.fs * 0.7

        Text {
            width: parent.width
            text: app.estado
            color: 'white'
            font.pixelSize: app.fs
            font.bold: true
            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
            horizontalAlignment: Text.AlignHCenter
            Accessible.role: Accessible.StaticText
            Accessible.name: text
        }
        Text {
            width: parent.width
            text: app.tiempo(app.grabador ? app.grabador.duracion : 0)
            color: 'white'
            font.pixelSize: app.fs * 3
            font.bold: true
            horizontalAlignment: Text.AlignHCenter
            Accessible.role: Accessible.StaticText
            Accessible.name: text
        }
        // Volumen del micrófono
        Rectangle {
            width: parent.width
            height: app.fs * 0.8
            color: 'black'
            border.color: 'white'
            border.width: 2
            Accessible.ignored: true
            Rectangle {
                height: parent.height
                width: parent.width * Math.sqrt(app.grabador ? app.grabador.nivel : 0)
                color: 'white'
            }
        }
        Boton {
            enabled: app.grabador !== null
            texto: app.grabando ? "DETENER" : "GRABAR"
            onTocado: app.grabarODetener()
        }
        Boton {
            readonly property bool sonando: reproductor.playbackState === MediaPlayer.PlayingState
            enabled: app.ultimo !== "" && !app.grabando
            texto: sonando ? "PARAR" : "ESCUCHAR"
            onTocado: {
                if (sonando) {
                    reproductor.stop()
                    return
                }
                reproductor.source = ""
                reproductor.source = "file://" + app.ultimo
                reproductor.play()
            }
        }
        Boton {
            texto: "CERRAR"
            onTocado: {
                if (app.grabando) app.grabador.detener()
                Qt.quit()
            }
        }
    }
}
