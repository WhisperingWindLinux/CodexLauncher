#pragma once

#include "PrivateDirectory.h"
#include "ProbeTypes.h"

#include <array>

namespace probe {

struct PreparedRun
{
    QString id;
    std::array<QString, 2> profiles;
};

struct ProfilePaths
{
    QString codexHome;
    QString electronData;
};

QString systemHome();
QString diagnosticPath(const QString &path, const QString &home);
bool isUuid(const QString &value);

// Creates a new run exclusively. A partial run is left isolated on failure and
// cannot be selected without all required directories.
Result prepareRun(const QString &home, PreparedRun &run);
Result resolveProfile(const QString &home, const QString &run, const QString &profile,
                      ProfilePaths &paths);
Result checkDisposableAccount(const QString &home);

// The persistent sentinel is harmless after close. The kernel releases the
// exclusive lease on exit, including a crash, without deleting a lock file.
Result acquireTransition(const QString &home, FileDescriptor &lease);

} // namespace probe
