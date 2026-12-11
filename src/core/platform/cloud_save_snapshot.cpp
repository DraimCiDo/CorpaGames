#include "cloud_save_snapshot.h"

#include "cloud_save_profile.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QMap>
#include <QRegularExpression>
#include <QSet>
#include <iterator>

#ifdef Q_OS_UNIX
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#elif defined(Q_OS_WIN)
#include <qt_windows.h>
#include <fcntl.h>
#include <io.h>
#endif

namespace arachnel::core {
namespace {

constexpr qint64 maxBytes = 8 * 1024 * 1024;
constexpr int maxFiles = 256;
constexpr int maxEntriesExamined = 8192;

} // namespace

bool openCloudSaveFile(QFile& file, const QString& path)
{
#ifdef Q_OS_UNIX
    const auto parts = path.split(u'/', Qt::SkipEmptyParts);
    if (!QDir::isAbsolutePath(path) || parts.isEmpty())
        return false;
    int parent = ::open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    for (qsizetype index = 0; index < parts.size() && parent >= 0; ++index) {
        const bool last = index == parts.size() - 1;
        const int flags = O_RDONLY | O_NOFOLLOW | O_CLOEXEC | (last ? O_NONBLOCK : O_DIRECTORY);
        const int next = ::openat(parent, QFile::encodeName(parts[index]).constData(), flags);
        ::close(parent);
        parent = next;
    }
    if (parent < 0)
        return false;
    struct stat identity {};
    if (::fstat(parent, &identity) == 0 && S_ISREG(identity.st_mode) && identity.st_nlink == 1
        && file.open(parent, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle))
        return true;
    ::close(parent);
    return false;
#elif defined(Q_OS_WIN)
    const auto nativePath = QDir::toNativeSeparators(path);
    const auto handle = CreateFileW(reinterpret_cast<LPCWSTR>(nativePath.utf16()), GENERIC_READ, FILE_SHARE_READ,
                                    nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        return false;
    BY_HANDLE_FILE_INFORMATION info{};
    wchar_t buffer[512];
    const auto length = GetFinalPathNameByHandleW(handle, buffer, DWORD(std::size(buffer)), FILE_NAME_NORMALIZED);
    const QString expected = nativePath.startsWith(QStringLiteral("\\\\"))
        ? QStringLiteral("\\\\?\\UNC\\") + nativePath.mid(2) : QStringLiteral("\\\\?\\") + nativePath;
    if (!GetFileInformationByHandle(handle, &info) || info.nNumberOfLinks != 1
        || (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
        || length == 0 || length >= std::size(buffer)
        || QString::fromWCharArray(buffer, length).compare(expected, Qt::CaseInsensitive) != 0) {
        CloseHandle(handle);
        return false;
    }
    const int fd = _open_osfhandle(reinterpret_cast<intptr_t>(handle), _O_RDONLY | _O_BINARY);
    if (fd < 0) {
        CloseHandle(handle);
        return false;
    }
    if (file.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle))
        return true;
    _close(fd);
    return false;
#else
    return false;
#endif
}

namespace {

SaveSnapshot captureOnce(const QString& directory, const QStringList& patterns)
{
    if (!QDir::isAbsolutePath(directory) || !cloudSavePlainEntry(directory) || !QFileInfo(directory).isDir())
        return {QStringLiteral("unavailable"), {}};
    const QString root = QFileInfo(directory).canonicalFilePath();
    if (root.isEmpty())
        return {QStringLiteral("unavailable"), {}};

    QSet<QString> selected;
    int examined = 0;
    for (const auto& pattern : patterns) {
        const qsizetype slash = pattern.lastIndexOf(u'/');
        const auto relative = slash < 0 ? QString() : pattern.left(slash);
        const auto leaf = pattern.mid(slash + 1);
        QString sample = leaf;
        sample.replace(u'*', u'x');
        if (!portableSavePath(sample))
            return {QStringLiteral("unsafe"), {}};
        const auto folder = relative.isEmpty() ? root : checkedSaveDirectory(root, relative);
        if (folder.isEmpty()) {
            if (!portableSavePath(relative))
                return {QStringLiteral("unsafe"), {}};
            QString parent = root;
            for (const auto& part : relative.split(u'/')) {
                parent = QDir(parent).filePath(part);
                const QFileInfo entry(parent);
                if (entry.isSymLink() || entry.isJunction()
                    || (entry.exists() && (!entry.isDir() || !cloudSavePlainEntry(parent))))
                    return {QStringLiteral("unsafe"), {}};
                if (!entry.exists())
                    break;
            }
            continue;
        }
        const QRegularExpression match(QRegularExpression::wildcardToRegularExpression(leaf));
        QDirIterator entries(folder, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
        while (entries.hasNext()) {
            const QString path = entries.next();
            if (++examined > maxEntriesExamined)
                return {QStringLiteral("limit"), {}};
            if (!match.match(entries.fileName()).hasMatch())
                continue;
            const QString key = QDir(root).relativeFilePath(path);
            if (!portableSavePath(key) || !cloudSavePlainEntry(path) || !entries.fileInfo().isFile())
                return {QStringLiteral("unsafe"), {}};
            selected.insert(key);
            if (selected.size() > maxFiles)
                return {QStringLiteral("limit"), {}};
        }
    }

    QMap<QString, QString> sorted;
    QMap<QString, QString> parents;
    for (const auto& path : std::as_const(selected)) {
        const auto folded = path.toUpper();
        if (sorted.contains(folded))
            return {QStringLiteral("unsafe"), {}};
        sorted.insert(folded, path);
        for (auto split = path.indexOf(u'/'); split >= 0; split = path.indexOf(u'/', split + 1)) {
            const auto directoryName = path.left(split);
            const auto key = directoryName.toUpper();
            if (parents.contains(key) && parents.value(key) != directoryName)
                return {QStringLiteral("unsafe"), {}};
            parents.insert(key, directoryName);
        }
    }

    QJsonArray files;
    qint64 total = 0;
    for (const auto& path : std::as_const(sorted)) {
        if (parents.contains(path.toUpper()))
            return {QStringLiteral("unsafe"), {}};
        const auto absolute = QDir(root).filePath(path);
        QFile file;
        if (!openCloudSaveFile(file, absolute))
            return {QStringLiteral("unsafe"), {}};
        const auto expected = file.size();
        if (expected < 0 || expected > maxBytes - total)
            return {QStringLiteral("limit"), {}};
        const auto bytes = file.read(expected + 1);
        if (bytes.size() != expected || file.error() != QFileDevice::NoError)
            return {QStringLiteral("changed"), {}};
        total += bytes.size();
        files.append(QJsonObject{
            {QStringLiteral("path"), path}, {QStringLiteral("size"), bytes.size()},
            {QStringLiteral("sha256"), QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex())},
            {QStringLiteral("data"), QString::fromLatin1(bytes.toBase64())},
        });
    }
    return {files.isEmpty() ? QStringLiteral("empty") : QStringLiteral("ready"), files};
}

} // namespace

SaveSnapshot captureCloudSave(const QString& directory, const QStringList& patterns)
{
    const auto first = captureOnce(directory, patterns);
    if (first.status != QLatin1String("ready"))
        return first;
    const auto second = captureOnce(directory, patterns);
    return first.files == second.files ? first : SaveSnapshot{QStringLiteral("changed"), {}};
}

QJsonArray cloudSaveUploadFiles(const QJsonArray& files, const QJsonArray& baseManifest)
{
    QMap<QString, QJsonObject> previous;
    for (const auto& entry : baseManifest) {
        const auto file = entry.toObject();
        previous.insert(file.value(QStringLiteral("path")).toString(), file);
    }
    QJsonArray result;
    for (const auto& entry : files) {
        auto file = entry.toObject();
        auto metadata = file;
        metadata.remove(QStringLiteral("data"));
        if (previous.value(metadata.value(QStringLiteral("path")).toString()) == metadata)
            file.remove(QStringLiteral("data"));
        result.append(file);
    }
    return result;
}

} // namespace arachnel::core
