#include "multipista.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPermissions>
#include <QUrl>
#include <algorithm>
#include <cmath>

Multipista::Multipista(QObject *parent)
    : QObject(parent)
{
    connect(&m_reloj, &QTimer::timeout, this, &Multipista::revisar);
    m_reloj.setInterval(40);
}

Multipista::~Multipista()
{
    if (m_grabando)
        detener();                    // la voz queda guardada
    m_mezclador.parar();
    m_cancelar.store(true);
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
            publicar();
            emit cargada(id, aMs(s->cuadros()));
        }, Qt::QueuedConnection);
    });
    return id;
}

void Multipista::quitar(int id)
{
    auto &v = m_escena.pistas;
    v.erase(std::remove_if(v.begin(), v.end(), [id](const Escena::Pista &p) { return p.id == id; }), v.end());
    publicar();
}

void Multipista::limpiar()
{
    pausar();
    m_escena.pistas.clear();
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
    m_reaperturas = 0;
    if (m_posicion >= m_duracion)
        setPosicion(0);
    if (m_duracion <= 0)
        return false;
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
    if (m_grabando || m_esperando)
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
    publicar();
    setEstado(false, false);
    emit grabada(p.id, m_archivo, aMs(t.inicio), aMs(s->cuadros()));
    if (!guardado)
        fallar(QStringLiteral("No se pudo guardar la voz en ") + m_archivo);
    else if (!motivo.isEmpty())
        fallar(motivo);
}

void Multipista::revisar()
{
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
        if (++m_reaperturas > 5 || !m_mezclador.reproducir(p)) {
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
        return;
    }
    setPosicion(aMs(m_mezclador.posicion()));
}

// ---------- Exportar ----------

void Multipista::exportar(const QString &archivo)
{
    const QString destino = rutaLocal(archivo);
    if (m_duracion <= 0 || !QDir().mkpath(QFileInfo(destino).absolutePath())) {
        emit exportada(destino, false);
        return;
    }
    const std::string ruta = rutaC(destino);
    auto escena = std::make_shared<const Escena>(m_escena);
    enOtroHilo([this, escena, ruta, destino]() {
        constexpr int kParte = 4096;
        std::vector<float> f(kParte * 2);
        std::vector<int16_t> d(kParte * 2);
        EscritorWav w;
        bool ok = w.abrir(ruta, 2, Sonido::kFrecuencia);
        const int64_t fin = escena->fin();
        for (int64_t p = 0; ok && p < fin && !m_cancelar.load(); p += kParte) {
            const int n = int(std::min<int64_t>(kParte, fin - p));
            escena->mezclar(p, f.data(), n);
            for (int i = 0; i < n * 2; ++i)
                d[size_t(i)] = int16_t(std::lround(f[size_t(i)] * 32767.0f));
            ok = w.escribir(d.data(), size_t(n) * 2);
        }
        ok = w.cerrar() && ok && !m_cancelar.load();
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
