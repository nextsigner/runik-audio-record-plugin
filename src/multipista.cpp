#include "multipista.h"
#include "mp3.h"
#include "ritmo.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPermissions>
#include <QStringList>
#include <QVariantMap>
#include <QUrl>
#include <algorithm>
#include <cmath>
#include <utility>

Multipista::Multipista(QObject *parent)
    : QObject(parent)
{
    connect(&m_reloj, &QTimer::timeout, this, &Multipista::revisar);
    m_reloj.setInterval(40);
    connect(&m_relojMicrofono, &QTimer::timeout, this, &Multipista::revisarMicrofono);
    m_relojMicrofono.setInterval(50);
}

Multipista::~Multipista()
{
    if (m_grabando)
        detener();                    // la voz queda guardada
    m_mezclador.parar();
    m_cancelar.store(true);
    for (const ConEfectos &x : std::as_const(m_efectos))
        x.parar();
    for (auto &t : m_tareas)
        t->hilo.join();
}

QString Multipista::rutaLocal(const QString &archivo)
{
    return archivo.startsWith(QLatin1String("file:")) ? QUrl(archivo).toLocalFile() : archivo;
}

std::string Multipista::rutaC(const QString &archivo)
{
    return QFile::encodeName(archivo).toStdString();
}

template<typename F> void Multipista::enOtroHilo(F f)
{
    for (auto i = m_tareas.begin(); i != m_tareas.end();) {
        if ((*i)->lista.load()) {
            (*i)->hilo.join();
            i = m_tareas.erase(i);
        } else {
            ++i;
        }
    }
    m_tareas.push_back(std::make_unique<Tarea>());
    Tarea *t = m_tareas.back().get();
    t->hilo = std::thread([t, f]() {
        f();
        t->lista.store(true);
    });
}

// ---------- Pistas ----------

Escena::Pista *Multipista::buscar(int id)
{
    for (Escena::Pista &p : m_escena.pistas) {
        if (p.id == id)
            return &p;
    }
    return nullptr;
}

void Multipista::publicar()
{
    m_mezclador.ponerEscena(std::make_shared<const Escena>(m_escena));
    const int d = aMs(m_escena.fin());
    if (d != m_duracion) {
        m_duracion = d;
        emit duracionChanged();
    }
}

int Multipista::agregar(const QString &archivo, int inicio, qreal volumen)
{
    Escena::Pista p;
    p.id = m_siguiente++;
    p.inicio = aCuadros(inicio);
    p.volumen = float(std::clamp(volumen, 0.0, 4.0));
    m_escena.pistas.push_back(p);     // todavía sin sonido
    setCargando(m_cargando + 1);

    const int id = p.id;
    const std::string ruta = rutaC(rutaLocal(archivo));
    enOtroHilo([this, id, ruta]() {
        auto s = std::make_shared<Sonido>();
        std::string e;
        const bool ok = leerSonido(ruta, *s, e, m_cancelar);
        const QString error = QString::fromStdString(e);
        QMetaObject::invokeMethod(this, [this, id, ok, s, error]() {
            setCargando(m_cargando - 1);
            Escena::Pista *p = buscar(id);
            if (!p)
                return;               // se quitó mientras se leía
            if (!ok) {
                quitar(id);
                setError(error);
                emit noCargada(id, error);
                return;
            }
            p->sonido = s;
            ConEfectos &x = m_efectos[id];
            x.original = s;
            publicar();
            emit cargada(id, aMs(s->cuadros()));
            if (!x.pedidos.nada())
                procesar(id);
        }, Qt::QueuedConnection);
    });
    return id;
}

void Multipista::quitar(int id)
{
    auto &v = m_escena.pistas;
    v.erase(std::remove_if(v.begin(), v.end(), [id](const Escena::Pista &p) { return p.id == id; }), v.end());
    m_efectos[id].parar();
    m_efectos.remove(id);
    publicar();
}

void Multipista::limpiar()
{
    pausar();
    m_escena.pistas.clear();
    for (const ConEfectos &x : std::as_const(m_efectos))
        x.parar();
    m_efectos.clear();
    publicar();
    ir(0);
}

void Multipista::mover(int id, int inicio)
{
    if (Escena::Pista *p = buscar(id)) {
        p->inicio = aCuadros(inicio);
        publicar();
    }
}

void Multipista::recortar(int id, int desde, int hasta)
{
    if (Escena::Pista *p = buscar(id)) {
        p->corteDesde = aCuadros(std::max(0, desde));
        p->corteHasta = hasta < 0 ? -1 : aCuadros(hasta);
        publicar();
    }
}

// ---------- Efectos ----------

void Multipista::efectos(int id, int reverb, int eq, int compresion)
{
    QVariantMap m;
    m[QStringLiteral("reverb")] = reverb;
    m[QStringLiteral("eq")] = eq;
    m[QStringLiteral("comp")] = compresion;
    efectosVoz(id, m);
}

void Multipista::efectosVoz(int id, const QVariantMap &n)
{
    auto nivel = [&n](const char *k) { return std::clamp(n.value(QLatin1String(k)).toInt(), 0, 5); };
    Efectos e;
    e.reverb = nivel("reverb");
    e.eq = nivel("eq");
    e.comp = nivel("comp");
    e.afinacion = nivel("afinacion");
    e.eses = nivel("eses");
    e.puerta = nivel("puerta");
    e.doble = nivel("doble");
    e.ruido = nivel("ruido");
    e.graves = nivel("graves");
    e.medios = nivel("medios");
    e.agudos = nivel("agudos");
    e.eco = nivel("eco");
    e.flanger = nivel("flanger");
    e.coros = nivel("coros");
    e.ambiente = nivel("ambiente");
    if (e.ambiente > 0)
        e.lugar = std::max(0, int(listaLugares().indexOf(n.value(QStringLiteral("lugar")).toString())));
    e.ritmo = std::clamp(n.value(QStringLiteral("ritmo")).toInt(), -kRitmoMaximo, kRitmoMaximo);
    pedirEfectos(id, e);
}

QStringList Multipista::formatos() const
{
    return {QStringLiteral("mp3"), QStringLiteral("wav"), QStringLiteral("ogg"), QStringLiteral("opus"), QStringLiteral("flac")};
}

QStringList Multipista::listaEfectos() const
{
    return {QStringLiteral("ritmo"), QStringLiteral("ruido"), QStringLiteral("puerta"), QStringLiteral("afinacion"), QStringLiteral("eq"),
            QStringLiteral("graves"), QStringLiteral("medios"), QStringLiteral("agudos"), QStringLiteral("eses"),
            QStringLiteral("comp"), QStringLiteral("doble"), QStringLiteral("coros"), QStringLiteral("flanger"),
            QStringLiteral("eco"), QStringLiteral("reverb"), QStringLiteral("ambiente")};
}

QStringList Multipista::listaLugares() const        // en el orden de Efectos::lugar
{
    return {QStringLiteral("bano"), QStringLiteral("catedral"), QStringLiteral("estadio"), QStringLiteral("tunel"),
            QStringLiteral("telefono"), QStringLiteral("radio"), QStringLiteral("agua"), QStringLiteral("pared")};
}

void Multipista::pedirEfectos(int id, const Efectos &e)
{
    if (!buscar(id))
        return;
    ConEfectos &x = m_efectos[id];
    if (e == x.pedidos)
        return;
    x.pedidos = e;
    if (x.original)                   // si todavía se está leyendo, se aplican al terminar
        procesar(id);
}

void Multipista::procesar(int id)
{
    ConEfectos &x = m_efectos[id];
    const int vuelta = ++x.vuelta;
    x.parar();                        // lo pedido antes ya no sirve
    const auto cortar = std::make_shared<std::atomic<bool>>(false);
    x.cortar = cortar;
    if (x.pedidos.ritmo == 0)
        x.conRitmo.reset();
    if (x.pedidos.nada()) {
        if (Escena::Pista *p = buscar(id)) {
            p->sonido = x.original;
            publicar();
            emit procesada(id, aMs(x.original->cuadros()));
        }
        return;
    }
    m_procesando++;
    emit procesandoChanged();
    const std::shared_ptr<const Sonido> original = x.original;
    const Efectos e = x.pedidos;
    const std::shared_ptr<const Sonido> hecho = x.conRitmo && x.ritmo == e.ritmo ? x.conRitmo : nullptr;
    enOtroHilo([this, id, vuelta, original, hecho, e, cortar]() {
        std::shared_ptr<const Sonido> base = e.ritmo == 0 ? original : hecho;
        if (!base)
            base = cambiarRitmo(*original, e.ritmo, *cortar);
        std::shared_ptr<const Sonido> r = base;
        if (base && !e.soloRitmo())
            r = aplicarEfectos(*base, e, *cortar);
        QMetaObject::invokeMethod(this, [this, id, vuelta, base, r, e]() {
            m_procesando--;
            emit procesandoChanged();
            Escena::Pista *p = buscar(id);
            auto x = m_efectos.find(id);
            if (!r || !p || x == m_efectos.end() || x->vuelta != vuelta)
                return;               // se quitó o se pidió otra cosa mientras tanto
            if (e.ritmo != 0) {
                x->conRitmo = base;
                x->ritmo = e.ritmo;
            }
            p->sonido = r;
            publicar();
            emit procesada(id, aMs(r->cuadros()));
        }, Qt::QueuedConnection);
    });
}

// ---------- Unir dos pistas ----------

void Multipista::unir(int id1, int id2, const QString &archivo)
{
    const Escena::Pista *a = buscar(id1), *b = buscar(id2);
    const QString destino = rutaLocal(archivo);
    if (!a || !b || !a->sonido || !b->sonido || id1 == id2) {
        emit unida(destino, 0, false);
        return;
    }
    const Escena::Pista pa = *a, pb = *b;
    const int64_t ini = std::min(pa.inicio + pa.desde(), pb.inicio + pb.desde());
    const std::string ruta = rutaC(destino);
    QDir().mkpath(QFileInfo(destino).absolutePath());
    enOtroHilo([this, pa, pb, ini, ruta, destino]() {
        const int64_t fin = std::max(pa.inicio + pa.hasta(), pb.inicio + pb.hasta());
        const int canales = std::max(pa.sonido->canales, pb.sonido->canales);
        std::vector<float> m(size_t(fin - ini) * size_t(canales), 0.0f);
        for (const Escena::Pista *p : {&pa, &pb}) {
            const int c = p->sonido->canales;
            const float g = p->volumen / 32768.0f;
            for (int64_t k = p->desde(); k < p->hasta(); ++k) {
                const int64_t o = p->inicio + k - ini;
                for (int ch = 0; ch < canales; ++ch)
                    m[size_t(o * canales + ch)] += p->sonido->datos[size_t(k * c + std::min(ch, c - 1))] * g;
            }
        }
        std::vector<int16_t> d(m.size());
        for (size_t i = 0; i < m.size(); ++i) {
            float v = m[i];
            const float x = std::fabs(v);
            if (x > 0.9f)
                v = std::copysign(0.9f + 0.1f * std::tanh((x - 0.9f) / 0.1f), v);
            d[i] = int16_t(std::lround(v * 32767.0f));
        }
        EscritorWav w;
        bool ok = w.abrir(ruta, canales, Sonido::kFrecuencia) && w.escribir(d.data(), d.size());
        ok = w.cerrar() && ok && !m_cancelar.load();
        const int inicio = aMs(ini);
        QMetaObject::invokeMethod(this, [this, destino, inicio, ok]() { emit unida(destino, inicio, ok); },
                                  Qt::QueuedConnection);
    });
}

// ---------- Monitor ----------

void Multipista::setVolumenMonitor(qreal v)
{
    v = std::clamp(v, 0.0, 4.0);
    if (qFuzzyCompare(v + 1, m_volMonitor + 1))
        return;
    m_volMonitor = v;
    m_mezclador.ponerMonitor(m_monitor, float(v));
    emit monitorChanged();
}

void Multipista::setMonitor(bool si)
{
    if (si == m_monitor || (si && m_pidiendoPermiso))
        return;
    if (!si) {
        m_monitor = false;
        m_mezclador.ponerMonitor(false, float(m_volMonitor));
        if (!m_reproduciendo && m_mezclador.soloMonitor()) {
            m_reloj.stop();
            m_mezclador.parar();
            setNivel(0);
        }
        emit monitorChanged();
        return;
    }
    const QMicrophonePermission permiso;
    if (qApp->checkPermission(permiso) == Qt::PermissionStatus::Granted) {
        prenderMonitor();
        return;
    }
    m_pidiendoPermiso = true;
    qApp->requestPermission(permiso, this, [this](const QPermission &p) {
        m_pidiendoPermiso = false;
        if (p.status() == Qt::PermissionStatus::Granted)
            prenderMonitor();
        else
            fallar(QStringLiteral("Runik no tiene permiso para usar el micrófono. Se activa en Ajustes "
                                  "de Android, Aplicaciones, Runik, Permisos."));
    });
}

void Multipista::prenderMonitor()
{
    m_monitor = true;
    m_mezclador.ponerMonitor(true, float(m_volMonitor));
    emit monitorChanged();
    if (m_grabando)
        return;                       // ya está leyendo el micrófono
    if (m_reproduciendo) {            // se vuelve a abrir, ahora con el micrófono
        prepararMicrofono();
        if (!m_mezclador.reproducir(m_mezclador.posicion())) {
            pausar();
            fallar(QString::fromStdString(m_mezclador.error()));
        }
        return;
    }
    enReposo();
}

void Multipista::enReposo()
{
    if (!m_monitor || m_reproduciendo || m_grabando)
        return;
    m_reaperturas = 0;
    prepararMicrofono();
    if (!m_mezclador.escucharSolo()) {
        fallar(QString::fromStdString(m_mezclador.error()));
        return;
    }
    m_reloj.start();
}

// ---------- Micrófono ----------

void Multipista::setMicrofono(const QString &clave)
{
    if (clave == m_microfono)
        return;
    m_microfono = clave;
    emit microfonoChanged();
    // Con el monitor prendido se pasa enseguida. Grabando no: vale para la próxima
    if (!m_monitor || m_grabando)
        return;
    if (m_reproduciendo)
        prenderMonitor();
    else
        enReposo();
}

void Multipista::prepararMicrofono()
{
    int id = 0, delCelular = 0;
    const QVariantList lista = microfonos();
    for (const QVariant &v : lista) {
        const QVariantMap m = v.toMap();
        const int este = m.value(QStringLiteral("id")).toInt();
        if (id == 0 && !m_microfono.isEmpty() && m.value(QStringLiteral("clave")).toString() == m_microfono)
            id = este;
        if (delCelular == 0 && m.value(QStringLiteral("tipo")).toString() == QLatin1String("celular"))
            delCelular = este;
    }
    m_mezclador.ponerMicrofono(id != 0 ? id : delCelular);
}

// Solo el de un celular por USB (Runik Linux) hay que esperarlo: los demás están siempre listos
void Multipista::conectarMicrofono()
{
    prepararMicrofono();
    m_idConectando = m_mezclador.microfono();
    estadoMicrofono(true);
    m_relojMicrofono.start();
}

void Multipista::revisarMicrofono()
{
    if (m_mezclador.microfono() != m_idConectando)      // se eligió otro mientras tanto
        prepararMicrofono();
    if (m_mezclador.microfono() != m_idConectando) {
        m_idConectando = m_mezclador.microfono();
        estadoMicrofono(true);
    }
    const int e = estadoMicrofono(false);
    if (e == 0)
        return;
    m_relojMicrofono.stop();
    const bool grabar = m_grabarAlConectar;
    setGrabarAlConectar(false);
    const QString motivo = e > 0 ? QString() : errorMicrofono();
    emit microfonoListo(e > 0, motivo);
    if (!grabar)
        return;
    if (e > 0)
        empezarGrabacion();
    else
        fallar(QStringLiteral("No se pudo usar el micrófono del celular: ") + motivo);
}

void Multipista::setGrabarAlConectar(bool si)
{
    if (si == m_grabarAlConectar)
        return;
    m_grabarAlConectar = si;
    emit esperandoMicrofonoChanged();
}

QVariantMap Multipista::microfonoEnUso() const
{
    const int id = m_mezclador.microfonoReal();
    if (id != 0) {
        const QVariantList lista = microfonos();
        for (const QVariant &v : lista) {
            const QVariantMap m = v.toMap();
            if (m.value(QStringLiteral("id")).toInt() == id)
                return m;
        }
    }
    return {};
}

// ---------- Salida de audio ----------

void Multipista::setSalida(int id)
{
    if (id == m_mezclador.dispositivo())
        return;
    m_mezclador.ponerDispositivo(id);
    emit salidaChanged();
    // Si suena, se pasa enseguida. Grabando no: se correría la voz; vale para la próxima
    if (!m_reproduciendo && m_mezclador.soloMonitor()) {
        enReposo();
    } else if (m_reproduciendo && !m_grabando) {
        const int64_t p = m_mezclador.posicion();
        if (!m_mezclador.reproducir(p)) {
            pausar();
            fallar(QString::fromStdString(m_mezclador.error()));
        }
    }
}

#ifdef Q_OS_ANDROID
#include <QJniEnvironment>
#include <QJniObject>

// Constantes de android.media.AudioDeviceInfo (como en runik-acm-plugin)
static QString tipoDeSalida(int t)
{
    switch (t) {
    case 2: return QStringLiteral("parlante");
    case 3: case 4: return QStringLiteral("auricular");
    case 8: case 23: case 26: case 27: case 30: return QStringLiteral("bluetooth");
    case 11: case 12: case 22: return QStringLiteral("usb");
    case 9: case 10: case 29: return QStringLiteral("hdmi");
    case 5: case 6: case 13: case 14: case 19: case 20: case 21: case 25: return QStringLiteral("otra");
    default: return QString();
    }
}

// Los aparatos de audio conectados: 1 = entradas, 2 = salidas (AudioManager.GET_DEVICES_*)
static QList<QJniObject> aparatosDeAudio(int cuales)
{
    QList<QJniObject> lista;
    QJniEnvironment env;
    const QJniObject contexto = QNativeInterface::QAndroidApplication::context();
    const QJniObject servicio = contexto.callObjectMethod(
        "getSystemService", "(Ljava/lang/String;)Ljava/lang/Object;",
        QJniObject::fromString(QStringLiteral("audio")).object<jstring>());
    if (!servicio.isValid())
        return lista;
    const QJniObject aparatos = servicio.callObjectMethod(
        "getDevices", "(I)[Landroid/media/AudioDeviceInfo;", jint(cuales));
    if (!aparatos.isValid())
        return lista;
    jobjectArray arreglo = static_cast<jobjectArray>(aparatos.object());
    const jsize n = env->GetArrayLength(arreglo);
    for (jsize i = 0; i < n; ++i)
        lista.append(QJniObject::fromLocalRef(env->GetObjectArrayElement(arreglo, i)));
    return lista;
}

static QString nombreDeAparato(const QJniObject &a)
{
    const QJniObject pn = a.callObjectMethod("getProductName", "()Ljava/lang/CharSequence;");
    return pn.isValid() ? pn.toString().trimmed() : QString();
}

QVariantList Multipista::microfonos() const
{
    // Los Bluetooth no están: Android solo los abre en modo llamada, y toda la música sonaría como un teléfono
    QVariantList delCelular, otros;
    QStringList claves;
    const QList<QJniObject> aparatos = aparatosDeAudio(1);
    for (const QJniObject &a : aparatos) {
        const int t = a.callMethod<jint>("getType");
        const int id = a.callMethod<jint>("getId");
        QString tipo, texto, clave;
        bool primero = false;
        if (t == 15) {                       // TYPE_BUILTIN_MIC
            // Android 9 o más nuevo dice cuál es: "bottom" (el principal, abajo) o "back" (atrás)
            const QJniObject d = a.callObjectMethod("getAddress", "()Ljava/lang/String;");
            const QString lugar = d.isValid() ? d.toString().trimmed() : QString();
            tipo = QStringLiteral("celular");
            clave = tipo + QLatin1Char(':') + lugar;
            primero = lugar == QLatin1String("bottom");
            texto = primero ? QStringLiteral("Celular, el de abajo")
                  : lugar == QLatin1String("back") ? QStringLiteral("Celular, el de atrás")
                  : QStringLiteral("Celular");
        } else if (t == 3) {                 // TYPE_WIRED_HEADSET
            tipo = QStringLiteral("auricular");
            clave = tipo;
            texto = QStringLiteral("Auricular con cable");
        } else if (t == 11 || t == 12 || t == 22) {   // TYPE_USB_DEVICE, _ACCESSORY, _HEADSET
            const QString nombre = nombreDeAparato(a);
            tipo = QStringLiteral("usb");
            clave = tipo + QLatin1Char(':') + nombre;
            texto = (QStringLiteral("USB ") + nombre).trimmed();
        } else {
            continue;
        }
        if (claves.contains(clave))
            continue;
        claves << clave;
        const QVariantMap m{{QStringLiteral("id"), id}, {QStringLiteral("clave"), clave},
                            {QStringLiteral("tipo"), tipo}, {QStringLiteral("texto"), texto}};
        if (primero)
            delCelular.prepend(m);
        else
            (tipo == QLatin1String("celular") ? delCelular : otros).append(m);
    }
    return delCelular + otros;
}

int Multipista::estadoMicrofono(bool) { return 1; }
QString Multipista::errorMicrofono() const { return {}; }

QVariantList Multipista::salidas() const
{
    QVariantList lista;
    QStringList claves;
    const QList<QJniObject> aparatos = aparatosDeAudio(2);
    for (const QJniObject &a : aparatos) {
        const int t = a.callMethod<jint>("getType");
        const QString tipo = tipoDeSalida(t);
        if (tipo.isEmpty())
            continue;
        const QString nombre = nombreDeAparato(a);
        QString texto, clave;
        if (tipo == QLatin1String("parlante")) {
            texto = QStringLiteral("Parlante del celular");
            clave = tipo;
        } else {
            texto = tipo == QLatin1String("auricular") ? QStringLiteral("Auriculares con cable")
                  : tipo == QLatin1String("bluetooth") ? QStringLiteral("Bluetooth ") + nombre
                  : tipo == QLatin1String("usb") ? QStringLiteral("USB ") + nombre
                  : tipo == QLatin1String("hdmi") ? QStringLiteral("HDMI ") + nombre
                  : QStringLiteral("Salida ") + nombre;
            clave = tipo + QString::number(t) + QLatin1Char(':') + nombre;
        }
        if (claves.contains(clave))          // Android repite algunos (ej. el Bluetooth por varios perfiles)
            continue;
        claves << clave;
        lista.append(QVariantMap{{QStringLiteral("id"), a.callMethod<jint>("getId")},
                                 {QStringLiteral("clave"), clave},
                                 {QStringLiteral("tipo"), tipo},
                                 {QStringLiteral("texto"), texto.trimmed()}});
    }
    return lista;
}
#else
#include <aaudio/AAudio.h>

static QVariantList placas(bool entradas)
{
    QVariantList lista;
    for (const AparatoAlsa &a : aparatosAlsa(entradas)) {
        const QString nombre = QString::fromStdString(a.nombre), tipo = QString::fromStdString(a.tipo);
        const QString texto = tipo == QLatin1String("usb") ? QStringLiteral("USB ") + nombre
                            : tipo == QLatin1String("hdmi") ? nombre
                            : (entradas ? QStringLiteral("Micrófono de la PC: ") : QStringLiteral("Salida de la PC: ")) + nombre;
        lista.append(QVariantMap{{QStringLiteral("id"), a.id}, {QStringLiteral("clave"), tipo + QLatin1Char(':') + nombre},
                                 {QStringLiteral("tipo"), tipo}, {QStringLiteral("texto"), texto}});
    }
    return lista;
}

QVariantList Multipista::salidas() const { return placas(false); }

QVariantList Multipista::microfonos() const
{
    // El de un celular por USB va primero: sin elegir nada se usa ese, como en Android
    QVariantList lista;
    for (const CelularEnchufado &c : celularesEnchufados())
        lista.append(QVariantMap{{QStringLiteral("id"), c.id},
                                 {QStringLiteral("clave"), QStringLiteral("celular:") + QString::fromStdString(c.serie)},
                                 {QStringLiteral("tipo"), QStringLiteral("celular")},
                                 {QStringLiteral("texto"), QStringLiteral("Celular por USB: ") + QString::fromStdString(c.nombre)}});
    return lista + placas(true);
}

int Multipista::estadoMicrofono(bool conectar)
{
    if (conectar)
        conectarCelular(m_mezclador.microfono());
    return estadoCelular(m_mezclador.microfono());
}

QString Multipista::errorMicrofono() const { return QString::fromStdString(errorCelular()); }
#endif

void Multipista::volumen(int id, qreal valor)
{
    if (Escena::Pista *p = buscar(id)) {
        p->volumen = float(std::clamp(valor, 0.0, 4.0));
        publicar();
    }
}

void Multipista::silenciar(int id, bool si)
{
    if (Escena::Pista *p = buscar(id)) {
        p->callada = si;
        publicar();
    }
}

QVariantList Multipista::onda(int id, int desde, int hasta, int cantidad) const
{
    QVariantList r;
    cantidad = std::clamp(cantidad, 0, 10000);
    for (const Escena::Pista &p : m_escena.pistas) {
        if (p.id != id || !p.sonido || hasta <= desde)
            continue;
        const auto &picos = p.sonido->picos;
        const double ms = double(Sonido::kPorPico) * 1000 / Sonido::kFrecuencia;
        const double paso = double(hasta - desde) / ms / cantidad;
        r.reserve(cantidad);
        for (int i = 0; i < cantidad; ++i) {
            const int64_t a = int64_t(std::floor(desde / ms + i * paso));
            const int64_t b = std::max(a + 1, int64_t(std::floor(desde / ms + (i + 1) * paso)));
            int m = 0;
            for (int64_t k = std::max<int64_t>(0, a); k < std::min(b, int64_t(picos.size())); ++k)
                m = std::max(m, int(picos[size_t(k)]));
            r.append(m / 32767.0);
        }
    }
    return r;
}

// ---------- Reproducir y grabar ----------

bool Multipista::reproducir()
{
    if (m_reproduciendo)
        return true;
    setError(QString());
    m_esperando = false;
    setGrabarAlConectar(false);
    m_reaperturas = 0;
    if (m_posicion >= m_duracion)
        setPosicion(0);
    if (m_duracion <= 0)
        return false;
    prepararMicrofono();
    if (!m_mezclador.reproducir(aCuadros(m_posicion))) {
        fallar(QString::fromStdString(m_mezclador.error()));
        return false;
    }
    m_reloj.start();
    setEstado(true, false);
    return true;
}

void Multipista::pausar()
{
    m_esperando = false;
    setGrabarAlConectar(false);
    if (m_grabando) {
        detener();
        return;
    }
    if (!m_reproduciendo)
        return;
    m_reloj.stop();
    const int p = aMs(m_mezclador.posicion());
    m_mezclador.parar();
    setPosicion(std::min(p, m_duracion));
    setEstado(false, false);
    enReposo();
}

void Multipista::ir(int posicion)
{
    if (m_grabando)
        return;
    posicion = std::max(0, posicion);
    if (m_reproduciendo)
        m_mezclador.ir(aCuadros(posicion));
    setPosicion(posicion);
}

void Multipista::setAjuste(int ms)
{
    ms = std::clamp(ms, -2000, 2000);
    if (ms == m_ajuste)
        return;
    m_ajuste = ms;
    emit ajusteChanged();
}

void Multipista::grabar(const QString &archivo)
{
    if (m_grabando || m_esperando || m_grabarAlConectar)
        return;
    pausar();
    setError(QString());
    m_archivo = rutaLocal(archivo);
    const QMicrophonePermission permiso;
    if (qApp->checkPermission(permiso) == Qt::PermissionStatus::Granted) {
        empezarGrabacion();
        return;
    }
    m_esperando = true;
    qApp->requestPermission(permiso, this, [this](const QPermission &p) {
        if (!m_esperando)
            return;
        m_esperando = false;
        if (p.status() == Qt::PermissionStatus::Granted)
            empezarGrabacion();
        else
            fallar(QStringLiteral("Runik no tiene permiso para usar el micrófono. Se activa en Ajustes "
                                  "de Android, Aplicaciones, Runik, Permisos."));
    });
}

void Multipista::empezarGrabacion()
{
    const QString carpeta = QFileInfo(m_archivo).absolutePath();
    if (!QDir().mkpath(carpeta)) {
        fallar(QStringLiteral("No se pudo crear la carpeta ") + carpeta);
        return;
    }
    prepararMicrofono();
    // Si hay que conectar un celular, la música no arranca hasta que esté: se vuelve a llamar a esta función
    if (estadoMicrofono(false) <= 0) {
        setGrabarAlConectar(true);
        conectarMicrofono();
        return;
    }
    if (!m_mezclador.grabar(aCuadros(m_posicion), aCuadros(m_ajuste))) {
        fallar(QString::fromStdString(m_mezclador.error()));
        return;
    }
    m_reloj.start();
    setEstado(true, true);
}

void Multipista::detener()
{
    m_esperando = false;
    if (!m_grabando) {
        pausar();
        return;
    }
    m_reloj.stop();
    m_mezclador.parar();
    const QString motivo = QString::fromStdString(m_mezclador.error());
    Mezclador::Toma t = m_mezclador.sacarToma();
    qInfo() << "Multipista: retraso corregido" << aMs(t.retraso) << "ms" << (t.medida ? "(medido)" : "(sin medir)");
    setNivel(0);
    setPosicion(aMs(t.inicio));       // queda donde empezó, para escuchar lo grabado

    if (t.datos.empty()) {
        setEstado(false, false);
        enReposo();
        fallar(motivo.isEmpty() ? QStringLiteral("No se grabó nada") : motivo);
        return;
    }
    EscritorWav w;
    const bool abierto = w.abrir(rutaC(m_archivo), 1, Sonido::kFrecuencia)
                         && w.escribir(t.datos.data(), t.datos.size());
    const bool guardado = w.cerrar() && abierto;

    // Aunque no se haya podido escribir el archivo, la voz queda para escucharla
    auto s = std::make_shared<Sonido>();
    s->datos = std::move(t.datos);
    s->calcularPicos();
    Escena::Pista p;
    p.id = m_siguiente++;
    p.inicio = t.inicio;
    p.sonido = s;
    m_escena.pistas.push_back(p);
    m_efectos[p.id].original = s;
    publicar();
    setEstado(false, false);
    emit grabada(p.id, m_archivo, aMs(t.inicio), aMs(s->cuadros()));
    enReposo();
    if (!guardado)
        fallar(QStringLiteral("No se pudo guardar la voz en ") + m_archivo);
    else if (!motivo.isEmpty())
        fallar(motivo);
}

void Multipista::revisar()
{
    if (!m_reproduciendo && !m_grabando) {        // solo el monitor
        if (!m_mezclador.soloMonitor()) {
            m_reloj.stop();
            return;
        }
        if ((m_mezclador.perdida() || m_mezclador.cortada()) && ++m_reaperturas <= 5) {
            const bool sinCelular = m_mezclador.cortada() && estadoMicrofono(false) < 0;
            m_mezclador.parar();
            if (sinCelular) {              // insistir no sirve: se avisa por qué
                const QString motivo = errorMicrofono();
                setMonitor(false);
                m_reloj.stop();
                setNivel(0);
                fallar(QStringLiteral("Se apagó el monitor: ") + motivo);
                return;
            }
            prepararMicrofono();
            if (!m_mezclador.escucharSolo())
                fallar(QStringLiteral("Se perdió el monitor"));
            return;
        }
        setNivel(m_mezclador.nivel());
        return;
    }
    if (m_grabando) {
        if (m_mezclador.cortada() || m_mezclador.perdida()) {
            const bool salida = m_mezclador.perdida() && !m_mezclador.cortada();
            detener();
            if (salida)
                fallar(QStringLiteral("Cambió la salida de audio: se guardó lo grabado hasta ahí"));
            return;
        }
        setNivel(m_mezclador.nivel());
    } else if (m_mezclador.perdida()) {
        // Se conectó o desconectó un auricular: se sigue por la salida nueva
        const int64_t p = m_mezclador.posicion();
        if (++m_reaperturas > 5 && m_mezclador.dispositivo() != 0) {
            m_mezclador.ponerDispositivo(0);       // la elegida no anda: por la normal
            m_reaperturas = 0;
            emit salidaChanged();
        }
        prepararMicrofono();
        if (m_reaperturas > 5 || !m_mezclador.reproducir(p)) {
            pausar();
            fallar(QStringLiteral("Se perdió la salida de audio"));
            return;
        }
    } else if (m_mezclador.llegoAlFin()) {
        m_reloj.stop();
        m_mezclador.parar();
        setPosicion(m_duracion);
        setEstado(false, false);
        emit terminada();
        enReposo();
        return;
    }
    if (m_monitor)
        setNivel(m_mezclador.nivel());
    setPosicion(aMs(m_mezclador.posicion()));
}

// ---------- Exportar ----------

void Multipista::exportar(const QString &archivo)
{
    exportarMp3(archivo, {});
}

void Multipista::exportarMp3(const QString &archivo, const QVariantMap &datos)
{
    auto dato = [&datos](const char *k) { return datos.value(QLatin1String(k)).toString().trimmed().left(500).toStdString(); };
    DatosMp3 dm;
    dm.autor = dato("autor");
    dm.titulo = dato("titulo");
    dm.numero = dato("numero");
    dm.album = dato("album");
    dm.genero = dato("genero");
    dm.comentario = dato("comentario");
    const std::vector<unsigned char> id3 = etiquetaId3(dm);
    const QString destino = rutaLocal(archivo);
    if (m_duracion <= 0 || !QDir().mkpath(QFileInfo(destino).absolutePath())) {
        emit exportada(destino, false);
        return;
    }
    const std::string ruta = rutaC(destino);
    auto escena = std::make_shared<const Escena>(m_escena);
    enOtroHilo([this, escena, ruta, destino, id3]() {
        constexpr int kParte = 4096;
        std::vector<float> f(kParte * 2);
        std::vector<int16_t> d(kParte * 2);
        // .mp3 -> MP3 de 192 kbps; cualquier otro -> WAV
        const bool mp3 = destino.endsWith(QLatin1String(".mp3"), Qt::CaseInsensitive);
        EscritorWav w;
        EscritorMp3 m;
        bool ok = mp3 ? m.abrir(ruta, 2, Sonido::kFrecuencia, 192, id3) : w.abrir(ruta, 2, Sonido::kFrecuencia);
        const int64_t fin = escena->fin();
        for (int64_t p = 0; ok && p < fin && !m_cancelar.load(); p += kParte) {
            const int n = int(std::min<int64_t>(kParte, fin - p));
            escena->mezclar(p, f.data(), n);
            for (int i = 0; i < n * 2; ++i)
                d[size_t(i)] = int16_t(std::lround(f[size_t(i)] * 32767.0f));
            ok = mp3 ? m.escribir(d.data(), size_t(n)) : w.escribir(d.data(), size_t(n) * 2);
        }
        ok = (mp3 ? m.cerrar() : w.cerrar()) && ok && !m_cancelar.load();
        if (!ok)
            QFile::remove(destino);
        QMetaObject::invokeMethod(this, [this, destino, ok]() { emit exportada(destino, ok); },
                                  Qt::QueuedConnection);
    });
}

// ---------- Propiedades ----------

void Multipista::setEstado(bool reproduciendo, bool grabando)
{
    if (reproduciendo == m_reproduciendo && grabando == m_grabando)
        return;
    m_reproduciendo = reproduciendo;
    m_grabando = grabando;
    emit estadoChanged();
}

void Multipista::setPosicion(int ms)
{
    if (ms == m_posicion)
        return;
    m_posicion = ms;
    emit posicionChanged();
}

void Multipista::setNivel(qreal v)
{
    if (qFuzzyCompare(v + 1, m_nivel + 1))
        return;
    m_nivel = v;
    emit nivelChanged();
}

void Multipista::setCargando(int n)
{
    m_cargando = n;
    emit cargandoChanged();
}

void Multipista::setError(const QString &e)
{
    if (e == m_error)
        return;
    m_error = e;
    emit errorChanged();
}

void Multipista::fallar(const QString &e)
{
    qWarning() << "Multipista:" << e;
    setError(e);
    emit fallo(e);
}
