#ifndef AUDIORECORDQML_H
#define AUDIORECORDQML_H

#include <QObject>
#include <QString>
#include <QTimer>

#include "microfono.h"

// Tipo QML "AudioRecord" (import runik.AudioRecord). Ver README.md
class AudioRecordQml : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString carpeta READ carpeta WRITE setCarpeta NOTIFY carpetaChanged)
    Q_PROPERTY(QString archivo READ archivo NOTIFY archivoChanged)
    Q_PROPERTY(bool grabando READ grabando NOTIFY grabandoChanged)
    Q_PROPERTY(int duracion READ duracion NOTIFY duracionChanged)
    Q_PROPERTY(qreal nivel READ nivel NOTIFY nivelChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)

public:
    explicit AudioRecordQml(QObject *parent = nullptr);
    ~AudioRecordQml() override;

    QString carpeta() const { return m_carpeta; }
    void setCarpeta(const QString &carpeta);
    QString archivo() const { return m_archivo; }
    bool grabando() const { return m_grabando; }
    int duracion() const { return m_duracion; }
    qreal nivel() const { return m_nivel; }
    QString error() const { return m_error; }

    // Sin nombre, usa la fecha y la hora. Si falta el permiso, lo pide y después empieza.
    Q_INVOKABLE void grabar(const QString &nombre = QString());
    Q_INVOKABLE void detener();

signals:
    void carpetaChanged();
    void archivoChanged();
    void grabandoChanged();
    void duracionChanged();
    void nivelChanged();
    void errorChanged();
    void guardado(const QString &archivo, int duracion);
    void fallo(const QString &error);

private:
    static QString rutaLocal(const QString &archivo);
    QString elegirArchivo(const QString &nombre) const;
    void empezar();
    void revisar();
    void fallar(const QString &e);
    void setError(const QString &e);
    void setDuracion(int ms);
    void setNivel(qreal v);

    Microfono m_microfono;
    QTimer m_reloj;
    QString m_carpeta;
    QString m_archivo;
    QString m_nombre;            // el pedido en grabar()
    QString m_error;
    bool m_grabando = false;
    bool m_esperando = false;    // falta que se responda el permiso
    int m_duracion = 0;
    qreal m_nivel = 0;
};

#endif // AUDIORECORDQML_H
