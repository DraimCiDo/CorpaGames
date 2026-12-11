#include "core_controller_impl.h"
#include "lobby_installation.h"

#include <QClipboard>
#include <QDesktopServices>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QStandardPaths>
#if !defined(Q_OS_WIN)
#include <QFileDialog>
#endif

namespace arachnel::core {

void CoreController::touchLastPlayed(const QString& gameId)
{
    if (gameId.isEmpty())
        return;

    const LibraryGame* existing = m_libraryStore.gameById(gameId);
    if (!existing)
        return;

    LibraryGame game = *existing;
    game.lastPlayedAt = QDateTime::currentDateTime().toString(Qt::ISODate);
    m_libraryStore.upsertGame(game);
    enrichLibraryGameCover(game);
    // Do not beginResetModel() here - launch/stop run from QML Button onClicked.
    if (!m_library.replaceGame(game))
        syncLibraryFromStore();
}

void CoreController::launchGame(const QString& gameId, const QString& optionId)
{
    if (checkCloudSaveBeforeLaunch(gameId, optionId))
        launchPreparedGame(gameId, optionId);
}

void CoreController::launchPreparedGame(const QString& gameId, const QString& optionId)
{
    if (!m_launchController || m_runtimeSetupInProgress)
        return;
    for (const JobEntry& job : m_jobStore.jobs()) {
        if (job.kind == JobKind::Update && job.entryId == gameId && job.parentEntryId.isEmpty()
            && job.status == QStringLiteral("installing")) {
            showNotice(QCoreApplication::translate("Core", "Wait for the game update to finish"));
            return;
        }
    }
    const LibraryGame* game = m_libraryStore.gameById(gameId);
    if (!game)
        return;
    if (!prepareCloudSaveLaunch(gameId))
        return;
    if (game->isSteamImport()) {
        const bool joining = optionId.startsWith(QLatin1String("steam://"));
        const auto invitation = joining ? steamLobbyJoinUrl(optionId, game->steamAppId) : QUrl();
        if (joining && invitation.isEmpty()) {
            showNotice(QCoreApplication::translate("Core", "Could not open this game in Steam"));
            return;
        }
        bool ok = false;
        const uint appId = game->steamAppId.toUInt(&ok);
        if (ok && appId && QFileInfo(game->installPath).isDir()
            && QDesktopServices::openUrl(joining ? invitation : QUrl(QStringLiteral("steam://rungameid/%1").arg(appId))))
            touchLastPlayed(gameId);
        else
            showNotice(QCoreApplication::translate("Core", "Could not open this game in Steam"));
        return;
    }
    if (game->isLocalImport()) {
        m_launchController->launchGame(gameId, optionId);
        return;
    }
    prepareRuntimeDependenciesForGame(*game, [this, gameId, optionId](bool ready) {
        if (ready && m_launchController && prepareCloudSaveLaunch(gameId))
            m_launchController->launchGame(gameId, optionId);
    });
}

void CoreController::launchGameWithOption(const QString& gameId, const QString& optionId, bool rememberChoice)
{
    if (rememberChoice && m_launchController)
        m_launchController->setGameSelectedLaunchOption(gameId, optionId);
    launchGame(gameId, optionId);
}

QVariantList CoreController::gameLaunchOptions(const QString& gameId) const
{
    if (!m_launchController)
        return {};
    const auto opts = m_launchController->availableLaunchOptions(gameId);
    QVariantList out;
    out.reserve(opts.size());
    for (const auto& opt : opts) {
        out.append(QVariantMap{
            {QStringLiteral("id"), opt.id},
            {QStringLiteral("title"), opt.title},
            {QStringLiteral("executable"), opt.executable},
            {QStringLiteral("workingDirectory"), opt.workingDirectory},
            {QStringLiteral("arguments"), opt.arguments},
            {QStringLiteral("type"), opt.type},
            {QStringLiteral("isDefault"), opt.isDefault},
        });
    }
    return out;
}

void CoreController::setGameSelectedLaunchOption(const QString& gameId, const QString& optionId)
{
    if (m_launchController)
        m_launchController->setGameSelectedLaunchOption(gameId, optionId);
}

void CoreController::stopRunningGame()
{
    if (m_launchController)
        m_launchController->stopRunningGame();
}

QString CoreController::gameLaunchLog() const
{
    return m_launchController ? m_launchController->launchLogText() : QString();
}

QString CoreController::gameLaunchLog(const QString& gameId) const
{
    return m_launchController ? m_launchController->launchLogText(gameId) : QString();
}

QString CoreController::gameLaunchLogHeadline(const QString& gameId) const
{
    return m_launchController ? m_launchController->launchLogHeadline(gameId) : QString();
}

bool CoreController::hasGameLaunchLog(const QString& gameId) const
{
    return m_launchController && m_launchController->hasLaunchLog(gameId);
}

void CoreController::copyGameLaunchLog()
{
    copyGameLaunchLog(QString());
}

void CoreController::copyGameLaunchLog(const QString& gameId)
{
    const QString text = gameId.isEmpty() ? gameLaunchLog() : gameLaunchLog(gameId);
    if (QGuiApplication* gui = qobject_cast<QGuiApplication*>(QCoreApplication::instance())) {
        if (QClipboard* clipboard = gui->clipboard())
            clipboard->setText(text);
    }
    showNotice(QCoreApplication::translate("Core", "Launch log copied"));
}

void CoreController::copyGameLaunchLogForIssue(const QString& gameId)
{
    const QString text = gameLaunchLog(gameId);
    if (text.isEmpty())
        return;
    QString title = gameId;
    QString id = gameId;
    if (const LibraryGame* game = m_libraryStore.gameById(gameId)) {
        title = game->title;
        id = game->id;
    }
    const QString body =
        QStringLiteral("### Launch log - %1 (`%2`)\n\n```text\n%3\n```\n")
            .arg(title, id, text);
    if (QGuiApplication* gui = qobject_cast<QGuiApplication*>(QCoreApplication::instance())) {
        if (QClipboard* clipboard = gui->clipboard())
            clipboard->setText(body);
    }
    showNotice(QCoreApplication::translate("Core", "Copied for a GitHub issue"));
}

void CoreController::saveGameLaunchLog()
{
    saveGameLaunchLog(QString());
}

void CoreController::saveGameLaunchLog(const QString& gameId)
{
    const QString text = gameId.isEmpty() ? gameLaunchLog() : gameLaunchLog(gameId);
    if (text.isEmpty()
        || text == QCoreApplication::translate("Core", "No launch has been attempted for this game yet."))
        return;
    const QString defaultPath =
        QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
        + QStringLiteral("/log.txt");

    QString target;
#if defined(Q_OS_WIN)
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool comOwned = hr == S_OK;

    IFileSaveDialog* dialog = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_ALL,
                                   IID_PPV_ARGS(&dialog)))) {
        const COMDLG_FILTERSPEC filters[] = {
            {L"Text files (*.txt)", L"*.txt"},
            {L"All files (*.*)", L"*.*"},
        };
        dialog->SetFileTypes(2, filters);
        dialog->SetDefaultExtension(L"txt");
        const QString title = QCoreApplication::translate("Core", "Save launch log");
        dialog->SetTitle(reinterpret_cast<LPCWSTR>(title.utf16()));

        const QFileInfo info(defaultPath);
        const QString folderPath = info.absolutePath();
        const QString fileName = info.fileName();
        IShellItem* folder = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(reinterpret_cast<LPCWSTR>(folderPath.utf16()),
                                                  nullptr, IID_PPV_ARGS(&folder)))) {
            dialog->SetDefaultFolder(folder);
            dialog->SetFolder(folder);
            folder->Release();
        }
        dialog->SetFileName(reinterpret_cast<LPCWSTR>(fileName.utf16()));

        if (SUCCEEDED(dialog->Show(nullptr))) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dialog->GetResult(&item))) {
                PWSTR widePath = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &widePath))) {
                    target = QString::fromWCharArray(widePath);
                    CoTaskMemFree(widePath);
                }
                item->Release();
            }
        }
        dialog->Release();
    }

    if (comOwned)
        CoUninitialize();
#else
    target = QFileDialog::getSaveFileName(
        nullptr, QCoreApplication::translate("Core", "Save launch log"), defaultPath,
        QCoreApplication::translate("Core", "Text files (*.txt);;All files (*)"));
#endif
    if (target.isEmpty())
        return;

    QFile file(target);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        showNotice(QCoreApplication::translate("Core", "Could not save log: %1")
                       .arg(file.errorString()));
        return;
    }
    file.write(text.toUtf8());
    file.close();
    showNotice(QCoreApplication::translate("Core", "Launch log saved to %1").arg(target));
}

} // namespace arachnel::core
