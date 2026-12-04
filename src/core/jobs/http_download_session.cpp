#include "http_download_session.h"

#include <QDir>
#include <QSaveFile>
#include <QSharedPointer>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QUrl>
#include <QCoreApplication>

namespace arachnel::core {

struct HttpDownloadSession::Impl {
    QNetworkAccessManager network;
    QHash<QString, QNetworkReply*> replies;
};

namespace {

QString filenameFromContentDisposition(const QString& header)
{
    const QRegularExpression re(QStringLiteral(R"(filename\*?=(?:UTF-8''|")?([^";]+))"),
                              QRegularExpression::CaseInsensitiveOption);
    const auto match = re.match(header);
    if (!match.hasMatch())
        return {};
    return QUrl::fromPercentEncoding(match.captured(1).toUtf8());
}

QString sanitizeFileName(QString name)
{
    name.replace(QRegularExpression(QStringLiteral(R"([<>:"/\\|?*\p{Cc}])")), QStringLiteral("_"));
    name = name.trimmed();
    while (name.endsWith(u'.') || name.endsWith(u' '))
        name.chop(1);
    const auto stem = name.section(u'.', 0, 0).toUpper();
    static const QRegularExpression reserved(QStringLiteral("^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])$"));
    if (reserved.match(stem).hasMatch())
        return {};
    return name;
}

class DownloadFile
{
public:
    explicit DownloadFile(const QString& directory) : m_directory(directory) {}

    bool drain(QNetworkReply* reply)
    {
        if (reply->bytesAvailable() == 0)
            return true;
        if (!m_file.isOpen()) {
            QString name = filenameFromContentDisposition(
                reply->header(QNetworkRequest::ContentDispositionHeader).toString());
            if (name.isEmpty())
                name = QFileInfo(reply->url().path()).fileName();
            name = sanitizeFileName(name);
            m_file.setFileName(QDir(m_directory).absoluteFilePath(
                name.isEmpty() ? QStringLiteral("download.bin") : name));
            if (!m_file.open(QIODevice::WriteOnly))
                return false;
        }

        while (reply->bytesAvailable() > 0) {
            const QByteArray chunk = reply->read(128 * 1024);
            if (chunk.isEmpty() || m_file.write(chunk) != chunk.size())
                return false;
            m_bytes += chunk.size();
        }
        return true;
    }

    bool commit(QNetworkReply* reply)
    {
        bool lengthKnown = false;
        const auto length = reply->header(QNetworkRequest::ContentLengthHeader).toLongLong(&lengthKnown);
        return m_bytes > 0 && (!lengthKnown || length == m_bytes) && m_file.commit();
    }

    QString fileName() const { return m_file.fileName(); }
    bool writeFailed = false;

private:
    QString m_directory;
    QSaveFile m_file;
    qint64 m_bytes = 0;
};

} // namespace

HttpDownloadSession::HttpDownloadSession(QObject* parent)
    : QObject(parent)
    , m_impl(new Impl)
{
}

HttpDownloadSession::~HttpDownloadSession()
{
    shutdown();
}

void HttpDownloadSession::shutdown()
{
    if (!m_impl)
        return;

    for (auto it = m_impl->replies.begin(); it != m_impl->replies.end(); ++it) {
        QNetworkReply* reply = it.value();
        if (!reply)
            continue;
        reply->disconnect(this);
        reply->abort();
        delete reply;
    }
    m_impl->replies.clear();
    delete m_impl;
    m_impl = nullptr;
}

bool HttpDownloadSession::addJob(const QString& jobId, const QString& url, const QString& referer,
                                 const QString& saveDirectory)
{
    if (!m_impl)
        return false;
    if (jobId.isEmpty() || url.isEmpty() || saveDirectory.isEmpty())
        return false;
    if (m_impl->replies.contains(jobId))
        return false;

    const QUrl endpoint(url);
    if (!endpoint.isValid() || (endpoint.scheme() != QLatin1String("http") && endpoint.scheme() != QLatin1String("https"))
        || endpoint.host().isEmpty())
        return false;
    if (!QDir().mkpath(saveDirectory))
        return false;

    QNetworkRequest request(endpoint);
    request.setRawHeader("Accept-Encoding", "identity");
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Mozilla/5.0 (Windows NT 10.0; Win64; x64) CorpaGames/0.1"));
    if (!referer.isEmpty())
        request.setRawHeader("Referer", referer.toUtf8());

    QNetworkReply* reply = m_impl->network.get(request);
    reply->setReadBufferSize(256 * 1024);
    m_impl->replies.insert(jobId, reply);
    const auto output = QSharedPointer<DownloadFile>::create(saveDirectory);
    connect(reply, &QNetworkReply::readyRead, this, [reply, output]() {
        const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status != 200) {
            if (status >= 200 && status < 300)
                reply->abort();
            else
                reply->readAll();
            return;
        }
        if (!output->drain(reply)) {
            output->writeFailed = true;
            reply->abort();
        }
    });

    connect(reply, &QNetworkReply::downloadProgress, this,
            [this, jobId](qint64 received, qint64 total) {
                const int progress =
                    total > 0 ? static_cast<int>((received * 100) / total) : 0;
                emit httpProgress(jobId, progress, received, total);
            });

    connect(reply, &QNetworkReply::finished, this, [this, jobId, reply, output]() {
        m_impl->replies.remove(jobId);
        reply->deleteLater();

        const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (output->writeFailed) {
            emit httpFailed(jobId, QCoreApplication::translate("Core", "Failed to write the downloaded file"));
        } else if (reply->error() != QNetworkReply::NoError) {
            emit httpFailed(jobId, reply->errorString());
        } else if (status != 200 || !output->drain(reply) || !output->commit(reply)) {
            emit httpFailed(jobId, QCoreApplication::translate("Core", "The download could not be saved in full"));
        } else {
            emit httpFinished(jobId, output->fileName());
        }
    });

    return true;
}

void HttpDownloadSession::cancel(const QString& jobId)
{
    if (!m_impl)
        return;
    if (QNetworkReply* reply = m_impl->replies.take(jobId)) {
        // Disconnect first so abort() cannot re-enter finished → deleteLater, then bare delete.
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
}

} // namespace arachnel::core
