#include "audiorecordqml.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPermissions>
#include <QStandardPaths>
#include <QUrl>

AudioRecordQml::AudioRecordQml(QObject *parent)
    : QObject(parent)
{
    // La misma carpeta Documents que usa Runik
#ifdef Q_OS_ANDROID
    const QString documentos = QDir(QStringLiteral("/sdcard")).exists()
                                   ? QStringLiteral("/sdcard/Documents")
                                   : QStringLiteral("/storage/emulated/0/Documents");
#else
    const QString documentos = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
#endif
    m_carpeta = documentos + QStringLiteral("/Grabaciones");

    connect(&m_reloj, &QTimer::timeout, this, &AudioRecordQml::revisar);
    m_reloj.setInterval(100);
}

AudioRecordQml::~AudioRecordQml()
{
    // Si la app se cierra grabando, el archivo queda guardado
    m_microfono.terminar();
}

QString AudioRecordQml::rutaLocal(const QString &archivo)
{
    if (archivo.startsWith(QLatin1String("file:")))
        return QUrl(archivo).toLocalFile();
    return archivo;
}

void AudioRecordQml::setCarpeta(const QString &carpeta)
{
    const QString c = rutaLocal(carpeta);
    if (c.isEmpty() || c == m_carpeta)
        return;
    m_carpeta = c;
    emit carpetaChanged();
}

// Devuelve la ruta completa. "nombre" puede ser vacío, un nombre o una ruta.
QString AudioRecordQml::elegirArchivo(const QString &nombre) const
{
    const QDir dir(m_carpeta);
    if (!nombre.isEmpty()) {
        QString r = dir.filePath(rutaLocal(nombre));   // una ruta completa queda igual
        if (!r.endsWith(QLatin1String(".wav"), Qt::CaseInsensitive))
            r += QLatin1String(".wav");
        return r;
    }
    const QString base = QStringLiteral("grabacion_")
                         + QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss"));
    QString r = dir.filePath(base + QStringLiteral(".wav"));
    for (int i = 2; QFile::exists(r); ++i)
        r = dir.filePath(base + QStringLiteral("_%1.wav").arg(i));
    return r;
}

void AudioRecordQml::grabar(const QString &nombre)
{
    if (m_grabando || m_esperando)
        return;
    m_nombre = nombre;
    setError(QString());

    const QMicrophonePermission permiso;
    if (qApp->checkPermission(permiso) == Qt::PermissionStatus::Granted) {
        empezar();
        return;
    }
    m_esperando = true;
    qApp->requestPermission(permiso, this, [this](const QPermission &p) {
        if (!m_esperando)
            return;              // se llamó a detener() antes de responder
        m_esperando = false;
        if (p.status() == Qt::PermissionStatus::Granted)
            empezar();
        else
            fallar(QStringLiteral("Runik no tiene permiso para usar el micrófono. Se activa en Ajustes "
                                  "de Android, Aplicaciones, Runik, Permisos."));
    });
}

void AudioRecordQml::empezar()
{
    const QString ruta = elegirArchivo(m_nombre);
    const QString carpeta = QFileInfo(ruta).absolutePath();
    if (!QDir().mkpath(carpeta)) {
        fallar(QStringLiteral("No se pudo crear la carpeta ") + carpeta);
        return;
    }
    if (!m_microfono.empezar(QFile::encodeName(ruta).toStdString())) {
        fallar(QString::fromStdString(m_microfono.error()));
        return;
    }
    if (ruta != m_archivo) {
        m_archivo = ruta;
        emit archivoChanged();
    }
    setDuracion(0);
    m_reloj.start();
    m_grabando = true;
    emit grabandoChanged();
}

void AudioRecordQml::detener()
{
    m_esperando = false;
    if (!m_grabando)
        return;
    m_reloj.stop();
    const bool hay = m_microfono.terminar();
    const QString e = QString::fromStdString(m_microfono.error());
    const QString archivo = m_archivo;
    const int ms = int(m_microfono.milisegundos());
    if (!hay)
        QFile::remove(archivo);   // solo tenía la cabecera

    setDuracion(ms);
    setNivel(0);
    m_grabando = false;
    emit grabandoChanged();
    // Si se cortó sola, avisa el motivo y también que se guardó lo grabado hasta ahí
    if (!e.isEmpty() || !hay)
        fallar(e.isEmpty() ? QStringLiteral("No se grabó nada") : e);
    if (hay)
        emit guardado(archivo, ms);
}

void AudioRecordQml::revisar()
{
    if (m_microfono.cortada()) {
        detener();
        return;
    }
    setDuracion(int(m_microfono.milisegundos()));
    setNivel(m_microfono.nivel());
}

void AudioRecordQml::fallar(const QString &e)
{
    qWarning() << "AudioRecord:" << e;
    setError(e);
    emit fallo(e);
}

void AudioRecordQml::setError(const QString &e)
{
    if (e == m_error)
        return;
    m_error = e;
    emit errorChanged();
}

void AudioRecordQml::setDuracion(int ms)
{
    if (ms == m_duracion)
        return;
    m_duracion = ms;
    emit duracionChanged();
}

void AudioRecordQml::setNivel(qreal v)
{
    if (qFuzzyCompare(v + 1, m_nivel + 1))
        return;
    m_nivel = v;
    emit nivelChanged();
}
