#pragma once

#include <QByteArray>
#include <QString>

namespace arachnel::core {

bool playProcessAlive(qint64 launchPid, const QString& executable, const QByteArray& sessionToken,
                      bool proton, qint64 launchedAtMs);

}
