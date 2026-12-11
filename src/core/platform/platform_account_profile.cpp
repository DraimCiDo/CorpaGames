#include "platform_account.h"

#include <QFile>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QNetworkRequest>

namespace arachnel::core {

void PlatformAccount::loadCustomization()
{
    if (!signedIn() || customizationBusy()) return;
    m_customizationError.clear();
    observeCustomization(m_network.get(apiRequest(QStringLiteral("/v1/me/profile-customization"), false)), false);
}

void PlatformAccount::saveCustomization(const QVariantMap& draft, const QUrl& avatar, const QUrl& cover,
                                       bool removeAvatar, bool removeCover)
{
    if (!signedIn() || customizationBusy()) return;
    m_customizationError.clear();
    QJsonObject data;
    for (const auto& key : {"summary", "theme", "favoriteGenres", "showFriends"})
        data.insert(QLatin1String(key), QJsonValue::fromVariant(draft.value(QLatin1String(key))));
    const auto upload = [&](const QUrl& url, bool remove, const QString& key) {
        if (remove) {
            data.insert(key, QJsonValue::Null);
            return true;
        }
        if (url.isEmpty()) return true;
        QFile file(url.toLocalFile());
        if (!url.isLocalFile() || !file.open(QIODevice::ReadOnly)) return false;
        const auto bytes = file.read(2 * 1024 * 1024 + 1);
        if (bytes.isEmpty() || bytes.size() > 2 * 1024 * 1024 || !file.atEnd()) return false;
        data.insert(key, QString::fromLatin1(bytes.toBase64()));
        return true;
    };
    if (!upload(avatar, removeAvatar, QStringLiteral("avatarUpload"))
        || !upload(cover, removeCover, QStringLiteral("coverUpload"))) {
        m_customizationError = tr("Choose a PNG, JPEG or WebP image up to 2 MiB.");
        emit customizationChanged();
        return;
    }
    observeCustomization(m_network.put(apiRequest(QStringLiteral("/v1/me/profile-customization")),
        QJsonDocument(data).toJson(QJsonDocument::Compact)), true);
}

void PlatformAccount::observeCustomization(QNetworkReply* reply, bool saving)
{
    m_customizationRequest = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, saving]() {
        reply->deleteLater();
        if (m_customizationRequest != reply) return;
        m_customizationRequest.clear();
        const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 401) {
            reset(tr("The CorpaGames session expired. Sign in again."));
            return;
        }
        const auto data = QJsonDocument::fromJson(reply->readAll()).object();
        const bool ok = status == 200 && data.contains("summary") && data.contains("theme")
            && data.value("favoriteGenres").isArray() && data.value("showFriends").isBool();
        if (ok) {
            m_customization = data.toVariantMap();
            m_customizationError.clear();
        } else {
            if (!saving) m_customization.clear();
            m_customizationError = status == 429 ? tr("Too many profile updates. Try again later.")
                : tr("Could not save or load profile appearance. Check the fields and images.");
        }
        emit customizationChanged();
        if (ok && saving) emit customizationSaved();
    });
    emit customizationChanged();
}

}
