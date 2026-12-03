#pragma once
#include "freetp_plugin.h"

namespace corpagames {
class OnlineFixPlugin final : public arachnel::core::ISourcePlugin
{
public:
    explicit OnlineFixPlugin(QString root);
    QString id() const override { return QStringLiteral("online-fix"); }
    QString name() const override { return QStringLiteral("Online-Fix"); }
    QString description() const override { return QStringLiteral("Public Online-Fix torrent catalog"); }
    QString version() const override { return QStringLiteral("0.2.1"); }
    QStringList capabilities() const override;
    QVector<arachnel::core::CatalogEntry> catalog() const override;
    QVector<arachnel::core::CatalogEntry> search(const QString& query) const override;
    std::optional<arachnel::core::CatalogEntry> entryById(const QString& id) const override;
    arachnel::core::InstallResult installFromDownload(const arachnel::core::InstallContext& ctx) const override;
    arachnel::core::InstallAnalysis analyzeDownload(const arachnel::core::InstallContext& ctx) const override;
    arachnel::core::InstallAnalysis analyzeFileNames(const QStringList& files) const override;
    std::optional<QString> detectUpdate(const arachnel::core::LibraryGame& local,
                                        const arachnel::core::CatalogEntry& remote) const override;
    arachnel::core::LaunchInfo launchInfo(const arachnel::core::LibraryGame& local) const override;
    void resetCatalogCache() override;
    arachnel::core::CatalogEntry resolveDownload(const arachnel::core::CatalogEntry& entry) const override;
private:
    QString m_root;
    freetp::FreetpPlugin m_backend;
    mutable bool m_refreshRequested = false;
    mutable QDateTime m_loaded;
    mutable QVector<arachnel::core::CatalogEntry> m_catalog;
};
}
