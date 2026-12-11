#include "play_process.h"

#include "process_tracker.h"
#include "wine_error_probe.h"

#include <QFile>
#include <QFileInfo>

#if defined(Q_OS_WIN)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <iterator>
#endif

namespace arachnel::core {
namespace {

#if defined(Q_OS_WIN)
bool matchesProcess(qint64 pid, const QString& executable, qint64 launchedAtMs)
{
    const HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE,
                                      static_cast<DWORD>(pid));
    if (!handle)
        return false;

    wchar_t image[32768];
    DWORD size = std::size(image);
    FILETIME creation, exit, kernel, user;
    const bool read = WaitForSingleObject(handle, 0) == WAIT_TIMEOUT
        && GetProcessTimes(handle, &creation, &exit, &kernel, &user)
        && QueryFullProcessImageNameW(handle, 0, image, &size);
    CloseHandle(handle);
    if (!read)
        return false;

    constexpr quint64 windowsEpochMs = 11'644'473'600'000ULL;
    const quint64 ticks = (quint64(creation.dwHighDateTime) << 32) | creation.dwLowDateTime;
    const qint64 createdAtMs = static_cast<qint64>(ticks / 10'000 - windowsEpochMs);
    const QString path = QFileInfo(QString::fromWCharArray(image, size)).canonicalFilePath();
    return createdAtMs >= launchedAtMs && path.compare(executable, Qt::CaseInsensitive) == 0;
}
#elif defined(Q_OS_LINUX)
bool mapsExecutable(const QString& processDirectory, const QString& executable)
{
    QFile maps(processDirectory + QStringLiteral("/maps"));
    if (!maps.open(QIODevice::ReadOnly))
        return false;

    const QByteArray path = ' ' + QFile::encodeName(executable);
    for (QByteArray line = maps.readLine(); !line.isEmpty(); line = maps.readLine()) {
        if (line.trimmed().endsWith(path))
            return true;
    }
    return false;
}

bool matchesProcess(qint64 pid, const QString& executable, const QByteArray& token, bool proton)
{
    const QString directory = QStringLiteral("/proc/%1").arg(pid);
    QFile environment(directory + QStringLiteral("/environ"));
    if (!environment.open(QIODevice::ReadOnly))
        return false;
    const QByteArray variable = QByteArrayLiteral("CORPAGAMES_PLAY_SESSION=") + token;
    if (!environment.readAll().split('\0').contains(variable))
        return false;
    if (proton)
        return mapsExecutable(directory, executable);
    return QFileInfo(directory + QStringLiteral("/exe")).symLinkTarget() == executable;
}
#endif

}

bool playProcessAlive(qint64 launchPid, const QString& executable, const QByteArray& sessionToken,
                      bool proton, qint64 launchedAtMs)
{
    if (launchPid <= 0 || executable.isEmpty() || sessionToken.isEmpty())
        return false;

#if defined(Q_OS_WIN)
    Q_UNUSED(proton);
    if (matchesProcess(launchPid, executable, launchedAtMs))
        return true;
    const auto pids = ProcessTracker::processTreePids(launchPid);
    for (const qint64 pid : pids) {
        if (pid != launchPid && matchesProcess(pid, executable, launchedAtMs))
            return true;
    }
#elif defined(Q_OS_LINUX)
    Q_UNUSED(launchedAtMs);
    if (matchesProcess(launchPid, executable, sessionToken, proton))
        return true;
    const auto pids = proton
        ? relatedLaunchPids(launchPid, {QFileInfo(executable).absolutePath(), QFileInfo(executable).fileName(), {}})
        : ProcessTracker::processTreePids(launchPid);
    for (const qint64 pid : pids) {
        if (pid != launchPid && matchesProcess(pid, executable, sessionToken, proton))
            return true;
    }
#else
    Q_UNUSED(proton);
    Q_UNUSED(launchedAtMs);
#endif
    return false;
}

}
