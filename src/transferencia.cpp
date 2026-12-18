#include "transferencia.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkReply>
#include <QUrl>

static QString rutaLocal(const QString &archivo)
{
    return archivo.startsWith(QLatin1String("file:")) ? QUrl(archivo).toLocalFile() : archivo;
}

Transferencia::~Transferencia()
{
    disconnect();
    cancelar();
}

qint64 Transferencia::bytes(const QString &archivo) const
{
    const QFileInfo f(rutaLocal(archivo));
    return f.isFile() ? f.size() : -1;
}

void Transferencia::cancelar()
{
    const auto pedidos = m_red.findChildren<QNetworkReply *>();
    for (QNetworkReply *r : pedidos)
        r->abort();
}

int Transferencia::pedir(const QString &metodo, const QString &url, const QVariantMap &cabeceras,
                         const QString &subir, const QString &bajar)
{
    const int id = m_siguiente++;
    const auto avisarError = [this, id](const QString &e) {
        QMetaObject::invokeMethod(this, [this, id, e]() { emit terminado(id, 0, QString(), e); },
                                  Qt::QueuedConnection);
        return id;
    };

    QFile *origen = nullptr;
    if (!subir.isEmpty()) {
        origen = new QFile(rutaLocal(subir));
        if (!origen->open(QIODevice::ReadOnly)) {
            delete origen;
            return avisarError(QStringLiteral("No se pudo leer ") + subir);
        }
    }
    QFile *destino = nullptr;
    const QString final = rutaLocal(bajar);
    if (!bajar.isEmpty()) {
        QDir().mkpath(QFileInfo(final).absolutePath());
        destino = new QFile(final + QStringLiteral(".parte"));
        if (!destino->open(QIODevice::WriteOnly)) {
            delete origen;
            delete destino;
            return avisarError(QStringLiteral("No se pudo guardar en ") + final);
        }
    }

    QNetworkRequest pedido{QUrl(url)};
    pedido.setHeader(QNetworkRequest::UserAgentHeader, "Runik-App/1.0");
    pedido.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
    pedido.setTransferTimeout(20000);            // 20 segundos sin que pase nada
    for (auto i = cabeceras.begin(); i != cabeceras.end(); ++i)
        pedido.setRawHeader(i.key().toUtf8(), i.value().toString().toUtf8());
    if (origen) {
        pedido.setHeader(QNetworkRequest::ContentLengthHeader, origen->size());
        pedido.setHeader(QNetworkRequest::ContentTypeHeader, "application/octet-stream");
    }
    QNetworkReply *r = m_red.sendCustomRequest(pedido, metodo.toUtf8(), origen);
    if (origen) {
        origen->setParent(r);
        connect(r, &QNetworkReply::uploadProgress, this, [this, id](qint64 hecho, qint64 total) {
            if (total > 0)
                emit progreso(id, qreal(hecho) / qreal(total));
        });
    }
    if (destino) {
        destino->setParent(r);
        connect(r, &QNetworkReply::readyRead, this, [r, destino]() {
            if (destino->write(r->readAll()) < 0)
                r->abort();
        });
        connect(r, &QNetworkReply::downloadProgress, this, [this, id](qint64 hecho, qint64 total) {
            if (total > 0)
                emit progreso(id, qreal(hecho) / qreal(total));
        });
    }
    connect(r, &QNetworkReply::finished, this, [this, r, id, destino, final]() {
        r->deleteLater();
        const int estado = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        bool ok = r->error() == QNetworkReply::NoError;
        QString error = ok ? QString() : r->errorString();
        QString cuerpo;
        if (destino) {
            if (r->isOpen())
                destino->write(r->readAll());
            destino->close();
            if (ok && destino->error() != QFileDevice::NoError) {
                ok = false;
                error = QStringLiteral("No se pudo guardar en ") + final;
            }
            if (ok) {
                QFile::remove(final);
                ok = destino->rename(final);
                if (!ok)
                    error = QStringLiteral("No se pudo guardar en ") + final;
            } else {
                // La respuesta era un mensaje de error, no el archivo
                if (estado >= 400 && destino->size() < 65536 && destino->open(QIODevice::ReadOnly)) {
                    cuerpo = QString::fromUtf8(destino->readAll());
                    destino->close();
                }
                destino->remove();
            }
        } else if (r->isOpen()) {
            cuerpo = QString::fromUtf8(r->readAll());
        }
        emit terminado(id, ok || estado >= 400 ? estado : 0, cuerpo, error);
    });
    return id;
}
