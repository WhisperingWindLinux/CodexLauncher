#pragma once

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <optional>

namespace probe {

enum class Outcome {
    Ok = 0,
    ProcessStartedProfileUnverified = 10,
    UsageError = 2,
    Blocked = 3,
    Failed = 4,
    Unknown = 5
};

struct Result
{
    Outcome outcome;
    QString message;
};

struct AppBundle
{
    QString path;
    QString executable;
    QString version;
    QString build;
};

struct ProcessIdentity
{
    int pid;
    qint64 startMicroseconds;

    bool operator==(const ProcessIdentity &) const = default;
};

struct ProcessSnapshot
{
    std::optional<ProcessIdentity> gui;
    QStringList blockers;
    QList<ProcessIdentity> companions;
};

struct LaunchPlan
{
    QStringList arguments;
    QMap<QString, QString> environment;
};

struct OpenResult
{
    Result result;
    int pid = 0;
};

} // namespace probe
