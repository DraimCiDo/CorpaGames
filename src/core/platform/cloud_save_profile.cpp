#include "cloud_save_profile.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLibrary>
#include <QRegularExpression>
#include <QSet>
#include <QUuid>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace arachnel::core {
namespace {

struct evp_pkey_st;
struct evp_md_ctx_st;
struct ossl_lib_ctx_st;
struct evp_pkey_ctx_st;
struct evp_md_st;
struct engine_st;

class SignatureVerifier
{
public:
    SignatureVerifier()
    {
#ifdef Q_OS_WIN
        library.setFileName(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("libcrypto-3-x64.dll")));
#elif defined(Q_OS_MACOS)
        library.setFileName(QStringLiteral("libcrypto.3.dylib"));
#else
        library.setFileName(QStringLiteral("libcrypto.so.3"));
#endif
        newKey = resolve<decltype(newKey)>("EVP_PKEY_new_raw_public_key_ex");
        freeKey = resolve<decltype(freeKey)>("EVP_PKEY_free");
        newContext = resolve<decltype(newContext)>("EVP_MD_CTX_new");
        freeContext = resolve<decltype(freeContext)>("EVP_MD_CTX_free");
        initialize = resolve<decltype(initialize)>("EVP_DigestVerifyInit");
        verify = resolve<decltype(verify)>("EVP_DigestVerify");
    }

    bool available() const { return newKey && freeKey && newContext && freeContext && initialize && verify; }

    bool matches(const QByteArray& payload, const QByteArray& keyBytes, const QByteArray& signature) const
    {
        if (!available() || keyBytes.size() != 32 || signature.size() != 64)
            return false;
        auto* key = newKey(nullptr, "ED25519", nullptr,
                           reinterpret_cast<const unsigned char*>(keyBytes.constData()), 32);
        if (!key)
            return false;
        auto* context = newContext();
        const bool valid = context && initialize(context, nullptr, nullptr, nullptr, key) == 1
            && verify(context, reinterpret_cast<const unsigned char*>(signature.constData()), 64,
                      reinterpret_cast<const unsigned char*>(payload.constData()), size_t(payload.size())) == 1;
        if (context)
            freeContext(context);
        freeKey(key);
        return valid;
    }

private:
    template<class Symbol>
    Symbol resolve(const char* name) { return reinterpret_cast<Symbol>(library.resolve(name)); }

    QLibrary library;
    evp_pkey_st* (*newKey)(ossl_lib_ctx_st*, const char*, const char*, const unsigned char*, size_t);
    void (*freeKey)(evp_pkey_st*);
    evp_md_ctx_st* (*newContext)();
    void (*freeContext)(evp_md_ctx_st*);
    int (*initialize)(evp_md_ctx_st*, evp_pkey_ctx_st**, const evp_md_st*, engine_st*, evp_pkey_st*);
    int (*verify)(evp_md_ctx_st*, const unsigned char*, size_t, const unsigned char*, size_t);
};

const SignatureVerifier& verifier()
{
    static const SignatureVerifier instance;
    return instance;
}

QByteArray decode(const QJsonValue& value)
{
    const QByteArray encoded = value.toString().toLatin1();
    const auto decoded = QByteArray::fromBase64Encoding(encoded, QByteArray::Base64UrlEncoding | QByteArray::AbortOnBase64DecodingErrors);
    return decoded && decoded.decoded.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals) == encoded
        ? decoded.decoded : QByteArray();
}

bool selector(const QString& value, bool optional = false)
{
    static const QRegularExpression controls(QStringLiteral("[\\p{Cc}\\p{Cf}\\p{Cs}]"));
    return (optional || !value.isEmpty()) && value.size() <= 200 && value == value.trimmed()
        && !controls.match(value).hasMatch();
}

bool rootAllowed(const QString& runtime, const QString& root)
{
    if (runtime == QLatin1String("windows"))
        return root == QLatin1String("install") || root == QLatin1String("documents")
            || root == QLatin1String("roaming") || root == QLatin1String("local-data");
    if (runtime == QLatin1String("linux"))
        return root == QLatin1String("install") || root == QLatin1String("data") || root == QLatin1String("config");
    if (runtime == QLatin1String("proton"))
        return root == QLatin1String("install") || root == QLatin1String("documents")
            || root == QLatin1String("roaming") || root == QLatin1String("local-data");
    return false;
}

bool portablePattern(const QString& pattern)
{
    QString sample = pattern;
    if (sample.left(sample.lastIndexOf(u'/') + 1).contains(u'*'))
        return false;
    sample.replace(u'*', u'x');
    return portableSavePath(sample);
}

bool sameInstallation(const SaveProfile& profile, const SaveInstallation& installation)
{
    return profile.gameId == installation.gameId && profile.source == installation.source
        && profile.entry == installation.entry && profile.version == installation.version
        && profile.runtime == installation.runtime && profile.launchOption == installation.launchOption;
}

} // namespace

bool cloudSaveCryptoAvailable()
{
    return verifier().available();
}

bool portableSavePath(const QString& path)
{
    if (path.isEmpty() || !path.isValidUtf16() || path.toUtf8().size() > 240
        || path.normalized(QString::NormalizationForm_C) != path)
        return false;
    static const QRegularExpression forbidden(QStringLiteral("[<>:\"\\\\|?*\\p{Cc}\\p{Cf}\\p{Cs}]"));
    static const QRegularExpression device(
        QStringLiteral("^(?:con|prn|aux|nul|conin\\$|conout\\$|(?:com|lpt)[1-9¹²³]) *$"),
        QRegularExpression::CaseInsensitiveOption);
    for (const QString& segment : path.split(u'/')) {
        if (segment.isEmpty() || segment.startsWith(u' ') || segment.endsWith(u' ') || segment.endsWith(u'.')
            || forbidden.match(segment).hasMatch() || device.match(segment.section(u'.', 0, 0)).hasMatch())
            return false;
    }
    return true;
}

std::optional<QList<SaveProfile>> parseVerifiedSaveProfiles(const QByteArray& envelope, const QByteArray& publicKey)
{
    if (publicKey.size() != 32 || envelope.size() > 256 * 1024)
        return std::nullopt;
    const auto wrapper = QJsonDocument::fromJson(envelope).object();
    const QByteArray payload = decode(wrapper.value(QStringLiteral("payload")));
    const QByteArray signature = decode(wrapper.value(QStringLiteral("signature")));
    if (payload.isEmpty() || !verifier().matches(payload, publicKey, signature))
        return std::nullopt;
    const auto document = QJsonDocument::fromJson(payload).object();
    const auto entries = document.value(QStringLiteral("profiles")).toArray();
    if (document.value(QStringLiteral("schemaVersion")).toInt() != 1
        || !document.value(QStringLiteral("profiles")).isArray() || entries.size() > 128)
        return std::nullopt;

    QList<SaveProfile> result;
    static const QRegularExpression slotName(QStringLiteral("^[a-z0-9][a-z0-9_-]{0,63}$"));
    for (const auto& entry : entries) {
        const auto row = entry.toObject();
        SaveProfile profile{
            row.value(QStringLiteral("gameId")).toString(), row.value(QStringLiteral("source")).toString(),
            row.value(QStringLiteral("entry")).toString(), row.value(QStringLiteral("version")).toString(),
            row.value(QStringLiteral("runtime")).toString(), row.value(QStringLiteral("launchOption")).toString(),
            row.value(QStringLiteral("slot")).toString(), row.value(QStringLiteral("root")).toString(),
            row.value(QStringLiteral("directory")).toString(), {},
        };
        const auto id = QUuid::fromString(profile.gameId);
        const auto patterns = row.value(QStringLiteral("patterns")).toArray();
        if (id.isNull() || id.toString(QUuid::WithoutBraces) != profile.gameId || !selector(profile.source)
            || !selector(profile.entry) || !selector(profile.version)
            || !row.value(QStringLiteral("launchOption")).isString() || !selector(profile.launchOption, true)
            || !slotName.match(profile.slot).hasMatch() || !rootAllowed(profile.runtime, profile.root)
            || !portableSavePath(profile.directory) || patterns.isEmpty() || patterns.size() > 32)
            return std::nullopt;
        for (const auto& value : patterns) {
            const QString pattern = value.toString();
            if (!portablePattern(pattern) || profile.patterns.contains(pattern))
                return std::nullopt;
            profile.patterns.append(pattern);
        }
        const SaveInstallation installation{profile.gameId, profile.source, profile.entry, profile.version,
                                             profile.runtime, profile.launchOption};
        if (selectSaveProfile(result, installation))
            return std::nullopt;
        result.append(std::move(profile));
    }
    return result;
}

QList<SaveProfile> verifiedSaveProfiles(const QByteArray& envelope, const QByteArray& publicKey)
{
    return parseVerifiedSaveProfiles(envelope, publicKey).value_or(QList<SaveProfile>());
}

const SaveProfile* selectSaveProfile(const QList<SaveProfile>& profiles, const SaveInstallation& installation)
{
    for (const auto& profile : profiles) {
        if (sameInstallation(profile, installation))
            return &profile;
    }
    return nullptr;
}

bool cloudSavePlainEntry(const QString& path)
{
    const QFileInfo entry(path);
    if (!entry.exists() || entry.isSymLink() || entry.isJunction())
        return false;
#ifdef Q_OS_WIN
    const auto native = QDir::toNativeSeparators(path);
    const auto attributes = GetFileAttributesW(reinterpret_cast<LPCWSTR>(native.utf16()));
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
        return false;
#endif
    return true;
}

QString checkedSaveDirectory(const QString& anchor, const QString& relative, bool allowMissingLeaf)
{
    if (!QDir::isAbsolutePath(anchor) || !portableSavePath(relative)
        || !cloudSavePlainEntry(anchor) || !QFileInfo(anchor).isDir())
        return {};
    QString current = QFileInfo(anchor).canonicalFilePath();
    if (current.isEmpty())
        return {};
    const auto parts = relative.split(u'/');
    for (qsizetype index = 0; index < parts.size(); ++index) {
        current = QDir(current).filePath(parts[index]);
        const QFileInfo entry(current);
        if (allowMissingLeaf && index == parts.size() - 1
            && !entry.exists() && !entry.isSymLink() && !entry.isJunction())
            return current;
        if (!cloudSavePlainEntry(current) || !QFileInfo(current).isDir())
            return {};
    }
    return current;
}

} // namespace arachnel::core
