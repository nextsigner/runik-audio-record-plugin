#ifndef TRANSFERENCIA_H
#define TRANSFERENCIA_H

#include <QNetworkAccessManager>
#include <QObject>
#include <QString>
#include <QVariantMap>

// Tipo QML "Transferencia" (import runik.AudioRecord). Ver README.md
// Pedidos HTTP que suben o bajan archivos sin cargarlos en QML.
class Transferencia : public QObject
{
    Q_OBJECT

public:
    explicit Transferencia(QObject *parent = nullptr) : QObject(parent) {}
    ~Transferencia() override;

    // subir: archivo que se manda como cuerpo. bajar: archivo donde se guarda la respuesta.
    // Devuelve el número del pedido, que llega en las señales.
    Q_INVOKABLE int pedir(const QString &metodo, const QString &url, const QVariantMap &cabeceras = {},
                          const QString &subir = QString(), const QString &bajar = QString());
    Q_INVOKABLE void cancelar();      // todos
    Q_INVOKABLE qint64 bytes(const QString &archivo) const;   // tamaño, o -1 si no existe

signals:
    void progreso(int pedido, qreal parte);                   // de 0 a 1
    // estado: código HTTP, o 0 si no hubo respuesta. cuerpo: vacío si se guardó en un archivo
    void terminado(int pedido, int estado, const QString &cuerpo, const QString &error);

private:
    QNetworkAccessManager m_red;
    int m_siguiente = 1;
};

#endif // TRANSFERENCIA_H
