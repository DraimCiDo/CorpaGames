#include "http_download_session.h"

#include "catalog_download_files.h"
#include "install_heuristics.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QMap>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QSharedPointer>
#include <QUrl>

#include <algorithm>
#include <filesystem>
#include <memory>
#include <utility>

namespace arachnel::core {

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

QString digest(const QByteArray& value)
{
    return QString::fromLatin1(QCryptographicHash::hash(value, QCryptographicHash::Sha256).toHex());
}

QString sourceKey(const QUrl& endpoint)
{
    return digest(endpoint.adjusted(QUrl::RemoveFragment).toEncoded());
}

QString bundleKey(const QString& jobId, const QStringList& urls)
{
    auto identity = QJsonArray::fromStringList(urls);
    identity.prepend(jobId);
    return digest(QJsonDocument(identity).toJson(QJsonDocument::Compact)).left(32);
}

QDir bundleStagingDirectory(const QString& directory, const QString& key)
{
    return QDir(QDir(directory).filePath(QStringLiteral(".corpagames-package-") + key));
}

bool completeFile(const QFileInfo& file, const CatalogDownloadFile& expected)
{
    if (!file.isFile() || file.isSymLink() || file.size() <= 0
        || (expected.size > 0 && file.size() != expected.size))
        return false;
    if (expected.sha256.isEmpty())
        return true;
    QFile contents(file.filePath());
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return contents.open(QIODevice::ReadOnly) && hash.addData(&contents)
        && hash.result() == expected.sha256;
}

QDir stagingDirectory(const QString& saveDirectory, const QString& jobId)
{
    return QDir(QDir(saveDirectory).filePath(QStringLiteral(".corpagames-http-") + digest(jobId.toUtf8())));
}

bool strongETag(const QByteArray& value)
{
    if (value.size() < 2 || value.size() > 512 || value.front() != '"' || value.back() != '"')
        return false;
    for (qsizetype i = 1; i < value.size() - 1; ++i) {
        const auto ch = static_cast<unsigned char>(value.at(i));
        if (ch < 0x21 || ch == 0x22 || ch == 0x7f)
            return false;
    }
    return true;
}

struct PartialDownload {
    QString effectiveSource;
    QString fileName;
    QByteArray etag;
    qint64 total = -1;
    qint64 offset = 0;
};

PartialDownload readPartial(const QDir& stage, const QUrl& endpoint)
{
    const QFileInfo metadata(stage.filePath(QStringLiteral("state.json")));
    const QFileInfo payload(stage.filePath(QStringLiteral("payload")));
    if (QFileInfo(stage.path()).isSymLink() || metadata.isSymLink() || payload.isSymLink() || !payload.isFile())
        return {};
    QFile state(metadata.filePath());
    if (!state.open(QIODevice::ReadOnly) || state.size() > 8192)
        return {};
    const auto json = QJsonDocument::fromJson(state.readAll()).object();
    const QString name = json.value(QStringLiteral("fileName")).toString();
    const auto tag = json.value(QStringLiteral("etag")).toString().toLatin1();
    const auto total = json.value(QStringLiteral("total")).toString().toLongLong();
    const QString effective = json.value(QStringLiteral("effectiveSource")).toString();
    if (json.value(QStringLiteral("source")).toString() != sourceKey(endpoint)
        || effective.size() != 64 || name.isEmpty() || sanitizeDownloadFileName(name) != name
        || !strongETag(tag) || payload.size() <= 0 || payload.size() >= total)
        return {};
    return {effective, name, tag, total, payload.size()};
}

bool replaceFile(const QString& source, const QString& destination)
{
    const auto nativePath = [](const QString& name) {
#ifdef Q_OS_WIN
        return std::filesystem::path(name.toStdWString());
#else
        return std::filesystem::path(QFile::encodeName(name).constData());
#endif
    };
    std::error_code error;
    std::filesystem::rename(nativePath(source), nativePath(destination), error);
    return !error;
}

class DownloadFile
{
public:
    enum class Error { None, InvalidResponse, Write, RetryFull, Integrity };

    DownloadFile(const QString& directory, const QString& jobId, const QUrl& endpoint,
                 const CatalogDownloadFile& expected = {})
        : m_directory(directory), m_stage(stagingDirectory(directory, jobId)), m_endpoint(endpoint),
          m_file(m_stage.filePath(QStringLiteral("payload"))),
          m_lock(m_stage.filePath(QStringLiteral("lock"))), m_expected(expected)
    {
        m_lock.setStaleLockTime(0);
        if (!m_expected.sha256.isEmpty())
            m_hash = std::make_unique<QCryptographicHash>(QCryptographicHash::Sha256);
    }

    bool prepare(bool allowResume)
    {
        if (QFileInfo(m_stage.path()).isSymLink() || !QDir().mkpath(m_stage.path()) || !m_lock.tryLock())
            return false;
        if (allowResume) {
            m_partial = readPartial(m_stage, m_endpoint);
            if ((!m_expected.name.isEmpty() && m_partial.fileName != m_expected.name)
                || (m_expected.size > 0 && m_partial.total != m_expected.size))
                m_partial = {};
        }
        return true;
    }

    bool hasRange() const { return m_partial.offset > 0; }
    qint64 written() const { return m_written; }
    qint64 total() const { return m_total; }
    QString destination() const { return m_directory.filePath(m_fileName); }

    void setRange(QNetworkRequest& request) const
    {
        if (hasRange()) {
            request.setRawHeader("Range", "bytes=" + QByteArray::number(m_partial.offset) + "-");
            request.setRawHeader("If-Range", m_partial.etag);
        }
    }

    bool drain(QNetworkReply* reply)
    {
        if (error != Error::None)
            return false;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status != 200 && status != 206) {
            reply->readAll();
            return true;
        }
        if (!m_file.isOpen() && !open(reply, status))
            return false;
        while (reply->bytesAvailable() > 0) {
            const QByteArray chunk = reply->read(128 * 1024);
            if (m_total >= 0 && chunk.size() > m_total - m_written) {
                error = m_expected.size > 0 ? Error::Integrity : Error::InvalidResponse;
                m_resumable = false;
                return false;
            }
            if (chunk.isEmpty() || m_file.write(chunk) != chunk.size()) {
                error = Error::Write;
                return false;
            }
            m_written += chunk.size();
            if (m_hash)
                m_hash->addData(chunk);
        }
        return true;
    }

    bool publish()
    {
        if ((m_expected.size > 0 && m_written != m_expected.size)
            || (m_hash && m_hash->result() != m_expected.sha256)) {
            error = Error::Integrity;
            return false;
        }
        if (!m_file.isOpen() || m_written <= 0 || (m_total >= 0 && m_written != m_total))
            return false;
        if (!m_file.flush()) {
            error = Error::Write;
            return false;
        }
        m_file.close();
        if (!replaceFile(m_file.fileName(), destination())) {
            error = Error::Write;
            return false;
        }
        close(true);
        return true;
    }

    void close(bool discard)
    {
        m_file.close();
        const qint64 size = QFileInfo(m_file.fileName()).size();
        if (discard || (m_opened && (!m_resumable || size <= 0 || size >= m_total))) {
            QFile::remove(m_file.fileName());
            QFile::remove(statePath());
        }
        m_lock.unlock();
        QDir().rmdir(m_stage.path());
    }

    bool shouldReportProgress()
    {
        if (!m_progress.isValid() || m_progress.elapsed() >= 120) {
            m_progress.restart();
            return m_opened;
        }
        return false;
    }

    Error error = Error::None;

private:
    QString statePath() const { return m_stage.filePath(QStringLiteral("state.json")); }

    bool open(QNetworkReply* reply, int status)
    {
        const QByteArray encoding = reply->rawHeader("Content-Encoding").trimmed().toLower();
        const bool identity = encoding.isEmpty() || encoding == "identity";
        bool knownLength = false;
        const auto length = reply->header(QNetworkRequest::ContentLengthHeader).toLongLong(&knownLength);
        if (status == 206) {
            const QByteArray expected = "bytes " + QByteArray::number(m_partial.offset) + "-"
                + QByteArray::number(m_partial.total - 1) + "/" + QByteArray::number(m_partial.total);
            if (!hasRange() || !identity || reply->rawHeader("ETag") != m_partial.etag
                || sourceKey(reply->url()) != m_partial.effectiveSource
                || reply->rawHeader("Content-Range").trimmed() != expected
                || (knownLength && length != m_partial.total - m_partial.offset)) {
                error = hasRange() ? Error::RetryFull : Error::InvalidResponse;
                return false;
            }
            if (m_hash) {
                QFile prefix(m_file.fileName());
                if (!prefix.open(QIODevice::ReadOnly) || prefix.size() != m_partial.offset
                    || !m_hash->addData(&prefix)) {
                    error = Error::RetryFull;
                    return false;
                }
            }
            if (!m_file.open(QIODevice::WriteOnly | QIODevice::Append) || m_file.size() != m_partial.offset) {
                error = Error::Write;
                return false;
            }
            m_fileName = m_partial.fileName;
            m_total = m_partial.total;
            m_written = m_partial.offset;
            m_resumable = true;
        } else {
            if (!identity || reply->hasRawHeader("Content-Range") || (knownLength && length <= 0)) {
                error = Error::InvalidResponse;
                return false;
            }
            if (m_expected.size > 0 && knownLength && length != m_expected.size) {
                error = Error::Integrity;
                return false;
            }
            const QFileInfo metadata(statePath());
            if (((metadata.exists() || metadata.isSymLink()) && !QFile::remove(statePath()))
                || QFileInfo(m_file.fileName()).isSymLink()
                || !m_file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                error = Error::Write;
                return false;
            }
            m_fileName = m_expected.name;
            if (m_fileName.isEmpty()) {
                QString name = filenameFromContentDisposition(
                    reply->header(QNetworkRequest::ContentDispositionHeader).toString());
                if (name.isEmpty())
                    name = QFileInfo(reply->url().path()).fileName();
                m_fileName = sanitizeDownloadFileName(name);
            }
            if (m_fileName.isEmpty())
                m_fileName = QStringLiteral("download.bin");
            m_total = m_expected.size > 0 ? m_expected.size : knownLength ? length : -1;
            const auto tag = reply->rawHeader("ETag");
            m_resumable = m_total > 0 && strongETag(tag) && writeState(reply->url(), tag);
        }
        m_opened = true;
        return true;
    }

    bool writeState(const QUrl& effective, const QByteArray& tag)
    {
        const QJsonObject data{{"source", sourceKey(m_endpoint)}, {"effectiveSource", sourceKey(effective)},
                               {"fileName", m_fileName}, {"etag", QString::fromLatin1(tag)},
                               {"total", QString::number(m_total)}};
        QSaveFile state(statePath());
        const auto json = QJsonDocument(data).toJson(QJsonDocument::Compact);
        return state.open(QIODevice::WriteOnly) && state.write(json) == json.size() && state.commit();
    }

    QDir m_directory;
    QDir m_stage;
    QUrl m_endpoint;
    QFile m_file;
    QLockFile m_lock;
    CatalogDownloadFile m_expected;
    std::unique_ptr<QCryptographicHash> m_hash;
    QElapsedTimer m_progress;
    PartialDownload m_partial;
    QString m_fileName;
    qint64 m_total = -1;
    qint64 m_written = 0;
    bool m_opened = false;
    bool m_resumable = false;
};

} // namespace

struct HttpDownloadSession::Impl {
    struct Transfer {
        QNetworkReply* reply;
        QSharedPointer<DownloadFile> file;
    };

    struct Bundle {
        QStringList urls;
        QList<CatalogDownloadFile> files;
        QString referer;
        QDir stage;
        QString destination;
        QSharedPointer<QLockFile> lock;
        qsizetype next = 0;
        qint64 completedBytes = 0;
    };

    QNetworkAccessManager network;
    QHash<QString, Transfer> transfers;
    QHash<QString, Bundle> bundles;
};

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

    const auto jobs = m_impl->transfers.keys();
    for (const auto& jobId : jobs)
        pause(jobId);
    delete m_impl;
    m_impl = nullptr;
}

bool HttpDownloadSession::addJob(const QString& jobId, const QString& url, const QString& referer,
                                 const QString& saveDirectory)
{
    return m_impl && !m_impl->bundles.contains(jobId)
        && start(jobId, url, referer, saveDirectory, true);
}

QStringList HttpDownloadSession::bundleUrls(const QString& selected, const QStringList& candidates)
{
    const QUrl primary(selected);
    const auto volume = archiveVolume(primary.fileName());
    if (!isHttpDownloadUrl(primary))
        return {};
    if (hasCatalogDownloadFile(primary)) {
        auto urls = candidates;
        if (!urls.contains(selected))
            urls.prepend(selected);
        return urls;
    }
    if (volume.kind == ArchiveVolumeKind::Single)
        return {};
    QMap<int, QString> parts{{volume.number, selected}};
    for (const auto& candidate : candidates) {
        const QUrl endpoint(candidate);
        const auto part = archiveVolume(endpoint.fileName());
        if (isHttpDownloadUrl(endpoint) && part.family() == volume.family() && !parts.contains(part.number))
            parts.insert(part.number, candidate);
    }
    if (parts.size() > 1)
        return parts.values();
    return {};
}

bool HttpDownloadSession::addBundle(const QString& jobId, const QStringList& urls,
                                    const QString& referer, const QString& saveDirectory)
{
    if (!m_impl || jobId.isEmpty() || saveDirectory.isEmpty() || urls.isEmpty()
        || m_impl->transfers.contains(jobId) || m_impl->bundles.contains(jobId))
        return false;

    const bool declared = hasCatalogDownloadFile(QUrl(urls.first()));
    if (!declared && urls.size() < 2)
        return false;
    QList<QPair<QString, CatalogDownloadFile>> members;
    for (const auto& reference : urls) {
        const QUrl url(reference);
        auto file = catalogDownloadFile(url);
        if (!isHttpDownloadUrl(url) || !file || hasCatalogDownloadFile(url) != declared)
            return false;
        if (!declared)
            file->name = url.fileName();
        members.append({reference, *file});
    }
    if (declared) {
        QSet<QString> names;
        QMap<QString, QMap<int, ArchiveVolume>> families;
        for (const auto& member : members) {
            const auto name = member.second.name.toCaseFolded();
            if (names.contains(name))
                return false;
            names.insert(name);
            const auto volume = archiveVolume(member.second.name);
            if (volume.kind == ArchiveVolumeKind::Single)
                continue;
            auto& series = families[volume.family()];
            if (series.contains(volume.number))
                return false;
            series.insert(volume.number, volume);
        }
        for (const auto& series : families) {
            const auto first = series.first();
            int expected = 1;
            for (auto part = series.cbegin(); part != series.cend(); ++part, ++expected) {
                if (part.key() != expected
                    || part.value().nameFor(part.key()).compare(first.nameFor(expected), Qt::CaseInsensitive) != 0)
                    return false;
            }
        }
        const auto first = archiveVolume(members.first().second.name);
        const bool sameSeries = first.kind != ArchiveVolumeKind::Single
            && std::all_of(members.cbegin(), members.cend(), [&](const auto& member) {
                return archiveVolume(member.second.name).family() == first.family();
            });
        if (sameSeries) {
            std::sort(members.begin(), members.end(), [](const auto& a, const auto& b) {
                return archiveVolume(a.second.name).number < archiveVolume(b.second.name).number;
            });
        }
        for (auto& member : members) {
            const auto volume = archiveVolume(member.second.name);
            if (volume.kind != ArchiveVolumeKind::Single)
                member.second.name = families.value(volume.family()).first().nameFor(volume.number);
        }
    }
    const auto first = archiveVolume(members.first().second.name);
    if (!declared && (first.kind == ArchiveVolumeKind::Single ? members.size() > 1 : first.number != 1))
        return false;
    QStringList orderedUrls;
    QList<CatalogDownloadFile> files;
    for (qsizetype i = 0; i < members.size(); ++i) {
        auto file = members.at(i).second;
        const auto name = declared ? file.name : first.nameFor(static_cast<int>(i + 1));
        if (sanitizeDownloadFileName(name) != name || file.name.compare(name, Qt::CaseInsensitive) != 0)
            return false;
        file.name = name;
        files.append(file);
        orderedUrls.append(members.at(i).first);
    }

    const QString key = bundleKey(jobId, urls);
    const QDir root(saveDirectory);
    if (!QDir().mkpath(root.path()))
        return false;
    const QDir stage = bundleStagingDirectory(saveDirectory, key);
    auto lock = QSharedPointer<QLockFile>::create(stage.path() + QStringLiteral(".lock"));
    lock->setStaleLockTime(0);
    if (!lock->tryLock())
        return false;
    const QFileInfo destination(root.filePath(QStringLiteral("package-") + key));
    if (QFileInfo(stage.path()).isSymLink() || destination.isSymLink())
        return false;
    if (destination.exists()) {
        if (!destination.isDir())
            return false;
        const QDir package(destination.filePath());
        if (package.entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot).size()
            != files.size())
            return false;
        for (const auto& file : files) {
            if (!completeFile(QFileInfo(package.filePath(file.name)), file))
                return false;
        }
        lock->unlock();
        emit httpFinished(jobId, destination.filePath());
        return true;
    }
    if (!QDir().mkpath(stage.path()))
        return false;
    m_impl->bundles.insert(jobId, {orderedUrls, files, referer, stage, destination.filePath(), std::move(lock)});
    advanceBundle(jobId);
    return true;
}

void HttpDownloadSession::advanceBundle(const QString& jobId, qint64 verifiedBytes)
{
    auto& bundle = m_impl->bundles[jobId];
    if (verifiedBytes > 0) {
        bundle.completedBytes += verifiedBytes;
        ++bundle.next;
    }
    while (bundle.next < bundle.files.size()) {
        const auto& expected = bundle.files.at(bundle.next);
        const QFileInfo file(bundle.stage.filePath(expected.name));
        if (!completeFile(file, expected)) {
            if ((expected.size > 0 || !expected.sha256.isEmpty()) && file.isFile() && !file.isSymLink())
                QFile::remove(file.filePath());
            const QFileInfo current(file.filePath());
            if (!current.exists() && !current.isSymLink()
                && start(jobId, bundle.urls.at(bundle.next), bundle.referer, bundle.stage.path(),
                         true, file.fileName()))
                return;
            m_impl->bundles.remove(jobId);
            emit httpFailed(jobId, QCoreApplication::translate("Core", "Could not download an archive volume"));
            return;
        }
        bundle.completedBytes += file.size();
        ++bundle.next;
    }
    const auto destination = bundle.destination;
    cancel(jobId, bundle.stage.path());
    const auto entries = bundle.stage.entryList(QDir::AllEntries | QDir::Hidden | QDir::System
                                                 | QDir::NoDotAndDotDot);
    const bool published = entries.size() == bundle.files.size()
        && replaceFile(bundle.stage.path(), destination);
    m_impl->bundles.remove(jobId);
    if (published)
        emit httpFinished(jobId, destination);
    else
        emit httpFailed(jobId, QCoreApplication::translate("Core", "Could not publish the downloaded archive volumes"));
}

bool HttpDownloadSession::start(const QString& jobId, const QString& url, const QString& referer,
                                const QString& saveDirectory, bool allowResume, const QString& fileName)
{
    const QUrl reference(url);
    auto expected = catalogDownloadFile(reference);
    const QUrl endpoint = reference.adjusted(QUrl::RemoveFragment);
    if (!m_impl || jobId.isEmpty() || saveDirectory.isEmpty() || m_impl->transfers.contains(jobId)
        || !isHttpDownloadUrl(endpoint) || !expected)
        return false;

    if (!fileName.isEmpty())
        expected->name = fileName;
    const auto file = QSharedPointer<DownloadFile>::create(saveDirectory, jobId, endpoint, *expected);
    if (!file->prepare(allowResume))
        return false;

    QNetworkRequest request(endpoint);
    request.setRawHeader("Accept-Encoding", "identity");
    request.setHeader(QNetworkRequest::UserAgentHeader,
                      QStringLiteral("Mozilla/5.0 (Windows NT 10.0; Win64; x64) CorpaGames/0.1"));
    if (!referer.isEmpty())
        request.setRawHeader("Referer", referer.toUtf8());
    file->setRange(request);

    auto* reply = m_impl->network.get(request);
    reply->setReadBufferSize(256 * 1024);
    m_impl->transfers.insert(jobId, {reply, file});
    connect(reply, &QNetworkReply::readyRead, this, [this, jobId, reply, file]() {
        if (!file->drain(reply)) {
            reply->abort();
            return;
        }
        if (file->shouldReportProgress()) {
            const auto total = file->total();
            const auto written = file->written();
            const auto progress = total > 0 ? static_cast<int>(100.0 * written / total) : 0;
            const auto bundle = m_impl->bundles.constFind(jobId);
            if (bundle == m_impl->bundles.cend())
                emit httpProgress(jobId, progress, written, qMax<qint64>(0, total));
            else
                emit httpProgress(jobId, static_cast<int>((100.0 * bundle->next + progress) / bundle->files.size()),
                                  bundle->completedBytes + written, 0);
        }
    });

    connect(reply, &QNetworkReply::finished, this, [=, this]() {
        m_impl->transfers.remove(jobId);
        reply->deleteLater();

        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        file->drain(reply);
        if (file->hasRange() && (status == 416 || file->error == DownloadFile::Error::RetryFull)) {
            file->close(true);
            if (start(jobId, url, referer, saveDirectory, false, fileName))
                return;
        } else if (file->error == DownloadFile::Error::None && reply->error() == QNetworkReply::NoError
                   && (status == 200 || status == 206) && file->publish()) {
            if (m_impl->bundles.contains(jobId))
                advanceBundle(jobId, file->written());
            else
                emit httpFinished(jobId, file->destination());
            return;
        } else {
            file->close(file->error == DownloadFile::Error::Integrity);
        }

        m_impl->bundles.remove(jobId);
        if (file->error == DownloadFile::Error::Integrity)
            emit httpFailed(jobId, QCoreApplication::translate("Core", "Downloaded file does not match the catalog: %1")
                                       .arg(expected->name));
        else if (file->error == DownloadFile::Error::Write)
            emit httpFailed(jobId, QCoreApplication::translate("Core", "Failed to write the downloaded file"));
        else if (file->error == DownloadFile::Error::None && reply->error() != QNetworkReply::NoError)
            emit httpFailed(jobId, reply->errorString());
        else
            emit httpFailed(jobId, QCoreApplication::translate("Core", "The download could not be saved in full"));
    });

    return true;
}

bool HttpDownloadSession::pause(const QString& jobId)
{
    const bool stopped = stop(jobId, false);
    if (m_impl)
        m_impl->bundles.remove(jobId);
    return stopped;
}

void HttpDownloadSession::cancel(const QString& jobId, const QString& saveDirectory,
                                 const QStringList& urls)
{
    if (!urls.isEmpty() && !jobId.isEmpty() && !saveDirectory.isEmpty()) {
        pause(jobId);
        QDir stage = bundleStagingDirectory(saveDirectory, bundleKey(jobId, urls));
        if (!stage.exists() || QFileInfo(stage.path()).isSymLink())
            return;
        QLockFile lock(stage.path() + QStringLiteral(".lock"));
        lock.setStaleLockTime(0);
        if (lock.tryLock())
            stage.removeRecursively();
        return;
    }
    if (stop(jobId, true) || jobId.isEmpty() || saveDirectory.isEmpty())
        return;

    const QDir stage = stagingDirectory(saveDirectory, jobId);
    if (!stage.exists() || QFileInfo(stage.path()).isSymLink())
        return;
    DownloadFile file(saveDirectory, jobId, {});
    if (file.prepare(false))
        file.close(true);
}

bool HttpDownloadSession::hasPartial(const QString& jobId, const QString& url,
                                     const QString& saveDirectory, const QStringList& urls) const
{
    if (!urls.isEmpty() && !jobId.isEmpty() && !saveDirectory.isEmpty()) {
        const QDir stage = bundleStagingDirectory(saveDirectory, bundleKey(jobId, urls));
        if (!stage.exists() || QFileInfo(stage.path()).isSymLink())
            return false;
        if (!stage.entryList(QDir::Files).isEmpty())
            return true;
        return std::any_of(urls.cbegin(), urls.cend(), [&](const QString& part) {
            return hasPartial(jobId, part, stage.path());
        });
    }
    return !jobId.isEmpty() && !saveDirectory.isEmpty()
        && readPartial(stagingDirectory(saveDirectory, jobId), QUrl(url)).offset > 0;
}

bool HttpDownloadSession::stop(const QString& jobId, bool discard)
{
    if (!m_impl)
        return false;
    const auto found = m_impl->transfers.find(jobId);
    if (found == m_impl->transfers.end())
        return false;
    const auto transfer = found.value();
    m_impl->transfers.erase(found);
    transfer.reply->disconnect(this);
    transfer.file->close(discard);
    transfer.reply->abort();
    transfer.reply->deleteLater();
    return true;
}

} // namespace arachnel::core
