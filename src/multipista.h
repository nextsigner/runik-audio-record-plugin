#ifndef MULTIPISTA_H
#define MULTIPISTA_H

#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantList>
#include <atomic>
#include <list>
#include <memory>
#include <thread>

#include "mezclador.h"
#include "efectos.h"

#include <QHash>
#include <QVariantMap>

// Tipo QML "Multipista" (import runik.AudioRecord). Ver README.md
// Varias pistas que suenan juntas, sin correrse, y grabación encima de ellas.
// Todos los tiempos son milisegundos.
class Multipista : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool reproduciendo READ reproduciendo NOTIFY estadoChanged)
    Q_PROPERTY(bool grabando READ grabando NOTIFY estadoChanged)
    Q_PROPERTY(int posicion READ posicion NOTIFY posicionChanged)
    Q_PROPERTY(int duracion READ duracion NOTIFY duracionChanged)
    Q_PROPERTY(qreal nivel READ nivel NOTIFY nivelChanged)
    Q_PROPERTY(int cargando READ cargando NOTIFY cargandoChanged)
    Q_PROPERTY(int ajuste READ ajuste WRITE setAjuste NOTIFY ajusteChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(int procesando READ procesando NOTIFY procesandoChanged)
    Q_PROPERTY(bool monitor READ monitor WRITE setMonitor NOTIFY monitorChanged)
    Q_PROPERTY(qreal volumenMonitor READ volumenMonitor WRITE setVolumenMonitor NOTIFY monitorChanged)
    Q_PROPERTY(int salida READ salida WRITE setSalida NOTIFY salidaChanged)
    Q_PROPERTY(QString microfono READ microfono WRITE setMicrofono NOTIFY microfonoChanged)
    Q_PROPERTY(bool esperandoMicrofono READ esperandoMicrofono NOTIFY esperandoMicrofonoChanged)

public:
    explicit Multipista(QObject *parent = nullptr);
    ~Multipista() override;

    bool reproduciendo() const { return m_reproduciendo; }   // también mientras graba
    bool grabando() const { return m_grabando; }
    int posicion() const { return m_posicion; }
    int duracion() const { return m_duracion; }
    qreal nivel() const { return m_nivel; }
    int cargando() const { return m_cargando; }
    int ajuste() const { return m_ajuste; }
    void setAjuste(int ms);
    QString error() const { return m_error; }
    // Monitor: la voz del micrófono por los auriculares mientras se canta. Desde la 1.8.0
    bool monitor() const { return m_monitor; }
    void setMonitor(bool si);
    qreal volumenMonitor() const { return m_volMonitor; }
    void setVolumenMonitor(qreal v);
    int procesando() const { return m_procesando; }
    int salida() const { return m_mezclador.dispositivo(); }
    void setSalida(int id);

    // Salidas de audio conectadas: [{id, clave, tipo, texto}]. "clave" no cambia al reconectar.
    Q_INVOKABLE QVariantList salidas() const;
    // Por dónde está sonando de verdad (id), o 0
    Q_INVOKABLE int suenaPor() const { return m_reproduciendo ? m_mezclador.dispositivoReal() : 0; }

    // Micrófono: "clave" de uno de microfonos(), o "" = el del celular. Si el elegido no está
    // conectado, se usa el del celular. Desde la 1.10.0
    QString microfono() const { return m_microfono; }
    void setMicrofono(const QString &clave);
    // Micrófonos conectados, primero los del celular: [{id, clave, tipo, texto}]
    Q_INVOKABLE QVariantList microfonos() const;
    // El que está abierto de verdad: uno de microfonos(), o vacío si no hay ninguno abierto o no se sabe
    Q_INVOKABLE QVariantMap microfonoEnUso() const;
    // En Runik Linux el micrófono puede ser el de un celular por USB, que tarda en conectarse. Esto lo va
    // conectando y avisa con microfonoListo(ok, error); con los demás avisa enseguida. Desde la 1.15.0
    Q_INVOKABLE void conectarMicrofono();
    // Se pidió grabar y falta que se conecte: empieza solo. detener() lo cancela. Desde la 1.15.0
    bool esperandoMicrofono() const { return m_grabarAlConectar; }

    // Pistas. agregar() devuelve el id enseguida; avisa con "cargada" cuando está lista
    Q_INVOKABLE int agregar(const QString &archivo, int inicio = 0, qreal volumen = 1);
    Q_INVOKABLE void quitar(int id);
    Q_INVOKABLE void limpiar();
    Q_INVOKABLE void mover(int id, int inicio);
    // Solo suena la parte del audio entre "desde" y "hasta" (-1 = hasta el final). No cambia el archivo
    Q_INVOKABLE void recortar(int id, int desde, int hasta = -1);
    // Efectos para voces, cada uno de 0 (apagado) a 5. Se preparan en otro hilo y avisan con
    // procesada(id, duracion): la duración crece por la cola de la reverberación. No cambia el archivo.
    Q_INVOKABLE void efectos(int id, int reverb, int eq, int compresion);
    // Todos los efectos: {reverb, eq, comp, afinacion, eses, puerta, doble}. Los que faltan, apagados. Desde la 1.6.0
    // Desde la 1.11.0 también ruido, graves, medios, agudos, eco, flanger y coros; y eq 3 es el 5 de antes
    Q_INVOKABLE void efectosVoz(int id, const QVariantMap &niveles);
    // Los efectos que tiene esta versión, en el orden en que se aplican. Desde la 1.11.0
    Q_INVOKABLE QStringList listaEfectos() const;
    // Desde la 1.12.0, efectosVoz acepta "ambiente" (0 a 5) y "lugar" (uno de estos)
    Q_INVOKABLE QStringList listaLugares() const;
    // Desde la 1.14.0, efectosVoz acepta "ritmo", de -50 a 50: la velocidad, sin cambiar el tono.
    // Los tiempos de recortar() y onda() son los del audio ya cambiado
    // Extensiones de los audios que se pueden agregar. Desde la 1.13.0, que suma ogg
    Q_INVOKABLE QStringList formatos() const;
    // Une dos pistas en un WAV nuevo, cada una en su lugar, con su volumen, sus efectos y sus cortes.
    // Avisa con unida(archivo, inicio, ok): "inicio" es donde empieza el audio unido. Desde la 1.9.0
    Q_INVOKABLE void unir(int id1, int id2, const QString &archivo);
    Q_INVOKABLE void volumen(int id, qreal valor);
    Q_INVOKABLE void silenciar(int id, bool si);
    // Picos de la onda, de 0 a 1: "cantidad" valores entre dos momentos del audio
    Q_INVOKABLE QVariantList onda(int id, int desde, int hasta, int cantidad) const;

    Q_INVOKABLE bool reproducir();
    Q_INVOKABLE void pausar();
    Q_INVOKABLE void ir(int posicion);
    // Graba una voz desde la posición actual mientras suena lo demás
    Q_INVOKABLE void grabar(const QString &archivo);
    Q_INVOKABLE void detener();       // corta; si grababa, guarda la voz como pista nueva
    // Guarda la mezcla de todo en un WAV estéreo. Avisa con "exportada"
    Q_INVOKABLE void exportar(const QString &archivo);
    // MP3 con datos: {autor, titulo, numero, album, genero, comentario}. Desde la 1.7.0
    Q_INVOKABLE void exportarMp3(const QString &archivo, const QVariantMap &datos);

signals:
    void estadoChanged();
    void posicionChanged();
    void duracionChanged();
    void nivelChanged();
    void cargandoChanged();
    void ajusteChanged();
    void errorChanged();
    void salidaChanged();
    void microfonoChanged();
    void microfonoListo(bool ok, const QString &error);
    void esperandoMicrofonoChanged();
    void procesandoChanged();
    void monitorChanged();
    void unida(const QString &archivo, int inicio, bool ok);
    void procesada(int id, int duracion);
    void cargada(int id, int duracion);
    void noCargada(int id, const QString &error);
    void grabada(int id, const QString &archivo, int inicio, int duracion);
    void exportada(const QString &archivo, bool ok);
    void terminada();                 // se llegó al final
    void fallo(const QString &error);

private:
    struct Tarea {
        std::thread hilo;
        std::atomic<bool> lista{false};
    };
    static QString rutaLocal(const QString &archivo);
    static std::string rutaC(const QString &archivo);
    static int64_t aCuadros(qint64 ms) { return ms * (Sonido::kFrecuencia / 1000); }
    static int aMs(int64_t cuadros) { return int(cuadros / (Sonido::kFrecuencia / 1000)); }
    template<typename F> void enOtroHilo(F f);
    Escena::Pista *buscar(int id);
    void publicar();                  // pasa los cambios al hilo del audio
    void empezarGrabacion();
    void revisar();
    void setEstado(bool reproduciendo, bool grabando);
    void setPosicion(int ms);
    void setNivel(qreal v);
    void setCargando(int n);
    void setError(const QString &e);
    void fallar(const QString &e);

    struct ConEfectos {
        std::shared_ptr<const Sonido> original;   // tal como se leyó o se grabó
        Efectos pedidos;
        // El original con otro ritmo, para no calcularlo otra vez al cambiar los demás efectos
        std::shared_ptr<const Sonido> conRitmo;
        int ritmo = 0;                            // el de conRitmo
        int vuelta = 0;                           // para descartar un proceso viejo
        std::shared_ptr<std::atomic<bool>> cortar;   // y para que no siga trabajando de más
        void parar() const { if (cortar) cortar->store(true); }
    };
    void procesar(int id);
    void prenderMonitor();
    void prepararMicrofono();         // antes de abrirlo: busca el id del elegido, que cambia al reconectar
    void enReposo();                  // sin reproducir: si el monitor está prendido, sigue sonando el micrófono
    void pedirEfectos(int id, const Efectos &e);
    QHash<int, ConEfectos> m_efectos;
    int m_procesando = 0;
    bool m_monitor = false;
    bool m_pidiendoPermiso = false;
    qreal m_volMonitor = 0.8;
    QString m_microfono;
    int estadoMicrofono(bool conectar);   // 1 listo, 0 conectando, -1 no se pudo
    QString errorMicrofono() const;
    void setGrabarAlConectar(bool si);
    void revisarMicrofono();
    QTimer m_relojMicrofono;
    int m_idConectando = 0;
    bool m_grabarAlConectar = false;

    Mezclador m_mezclador;
    Escena m_escena;
    QTimer m_reloj;
    std::list<std::unique_ptr<Tarea>> m_tareas;
    std::atomic<bool> m_cancelar{false};
    QString m_archivo;
    QString m_error;
    int m_siguiente = 1;
    int m_posicion = 0;
    int m_duracion = 0;
    int m_cargando = 0;
    int m_ajuste = 0;
    int m_reaperturas = 0;
    qreal m_nivel = 0;
    bool m_reproduciendo = false;
    bool m_grabando = false;
    bool m_esperando = false;         // falta que se responda el permiso
};

#endif // MULTIPISTA_H
