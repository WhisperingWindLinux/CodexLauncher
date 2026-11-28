#include "ProcessInspection.h"

#include "AppDiscovery.h"

#import <AppKit/AppKit.h>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <QVector>
#include <array>
#include <cerrno>
#include <libproc.h>
#include <signal.h>
#include <unistd.h>

namespace probe {
namespace {

struct ProcessEntry
{
    ProcessIdentity identity;
    int parent;
    QString executable;
};

std::optional<proc_bsdinfo> processInfo(int pid)
{
    proc_bsdinfo info{};
    if (proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info, sizeof(info)) != sizeof(info)) {
        return std::nullopt;
    }
    return info;
}

ProcessIdentity identityFor(const proc_bsdinfo &info)
{
    return {static_cast<int>(info.pbi_pid), static_cast<qint64>(info.pbi_start_tvsec) * 1000000 +
                                                static_cast<qint64>(info.pbi_start_tvusec)};
}

QString executableFor(int pid)
{
    std::array<char, PROC_PIDPATHINFO_MAXSIZE> path{};
    if (proc_pidpath(pid, path.data(), path.size()) <= 0) {
        return {};
    }
    return QFile::decodeName(path.data());
}

bool vanished(int pid)
{
    return kill(pid, 0) == -1 && errno == ESRCH;
}

std::optional<QVector<pid_t>> userPids()
{
    const int estimate = proc_listpids(PROC_UID_ONLY, getuid(), nullptr, 0);
    if (estimate <= 0) {
        return std::nullopt;
    }
    // libproc returns bytes. Leave headroom for ordinary turnover and reject a
    // full buffer rather than silently omitting possible writers.
    QVector<pid_t> pids(estimate / sizeof(pid_t) + 128);
    const int bytes = proc_listpids(PROC_UID_ONLY, getuid(), pids.data(),
                                    static_cast<int>(pids.size() * sizeof(pid_t)));
    if (bytes <= 0 || bytes % sizeof(pid_t) != 0 ||
        bytes >= static_cast<int>(pids.size() * sizeof(pid_t))) {
        return std::nullopt;
    }
    pids.resize(bytes / sizeof(pid_t));
    return pids;
}

QHash<int, ProcessEntry> collectProcesses(const QVector<pid_t> &pids, bool &complete)
{
    QHash<int, ProcessEntry> entries;
    for (const int pid : pids) {
        if (pid <= 0) {
            continue;
        }
        const auto before = processInfo(pid);
        const QString path = executableFor(pid);
        const auto after = processInfo(pid);
        if (!before || !after || path.isEmpty() || identityFor(*before) != identityFor(*after)) {
            complete = vanished(pid) && complete;
            continue;
        }
        if (after->pbi_uid == getuid() || after->pbi_ruid == getuid()) {
            entries.insert(pid, {identityFor(*after), static_cast<int>(after->pbi_ppid), path});
        }
    }
    return entries;
}

bool matchesGui(NSRunningApplication *running, const QString &identifier, const AppBundle &app)
{
    return running && !running.terminated &&
           [running.bundleIdentifier isEqualToString:identifier.toNSString()] &&
           QFileInfo(QString::fromNSString(running.bundleURL.path)).canonicalFilePath() ==
               app.path &&
           QFileInfo(QString::fromNSString(running.executableURL.path)).canonicalFilePath() ==
               app.executable;
}

bool isDescendant(const QHash<int, ProcessEntry> &entries, const ProcessEntry &entry,
                  const ProcessIdentity &gui)
{
    auto child = entry;
    for (int depth = 0; depth < 128 && child.parent > 1; ++depth) {
        const auto parent = entries.constFind(child.parent);
        if (parent == entries.cend() ||
            parent->identity.startMicroseconds > child.identity.startMicroseconds) {
            return false;
        }
        if (parent->identity == gui) {
            return true;
        }
        child = *parent;
    }
    return false;
}

bool isRelated(const QString &path, const AppBundle &app)
{
    const QString name = QFileInfo(path).fileName().toLower();
    return path.startsWith(app.path + u'/') || name == QStringLiteral("codex") ||
           name.startsWith(QStringLiteral("codex-")) || name.startsWith(QStringLiteral("codex_")) ||
           name == QStringLiteral("codexcli") ||
           name.startsWith(QStringLiteral("chatgpt helper")) ||
           name == QStringLiteral("skycomputeruseservice") ||
           path.contains(QStringLiteral("/.codex/"), Qt::CaseInsensitive) ||
           path.contains(QStringLiteral("/codex-cli/"), Qt::CaseInsensitive);
}

void identifyGui(const AppBundle &app, const QHash<int, ProcessEntry> &entries,
                 ProcessSnapshot &snapshot)
{
    for (NSRunningApplication *running in [NSRunningApplication
             runningApplicationsWithBundleIdentifier:codexBundleId.toNSString()]) {
        if (running.terminated) {
            continue;
        }
        const auto entry = entries.constFind(running.processIdentifier);
        if (snapshot.gui || !matchesGui(running, codexBundleId, app) || entry == entries.cend() ||
            entry->executable != app.executable) {
            snapshot.blockers.append(QStringLiteral("Unverified or additional Codex GUI."));
            continue;
        }
        snapshot.gui = entry->identity;
    }
}

} // namespace

ProcessSnapshot inspectProcesses(const AppBundle &app)
{
    @autoreleasepool {
        ProcessSnapshot snapshot;
        const auto pids = userPids();
        if (!pids) {
            snapshot.blockers.append(QStringLiteral("Cannot enumerate current-user processes."));
            return snapshot;
        }
        bool complete = true;
        const auto entries = collectProcesses(*pids, complete);
        if (!complete) {
            snapshot.blockers.append(
                QStringLiteral("Current-user process inventory is incomplete."));
        }
        identifyGui(app, entries, snapshot);
        for (const auto &entry : entries) {
            if (snapshot.gui && entry.identity == *snapshot.gui) {
                continue;
            }
            const bool related = isRelated(entry.executable, app);
            const bool fromBundle = entry.executable.startsWith(app.path + u'/');
            if (snapshot.gui && (!related || fromBundle) &&
                isDescendant(entries, entry, *snapshot.gui)) {
                snapshot.companions.append(entry.identity);
            } else if (entry.executable == app.executable) {
                snapshot.blockers.append(
                    QStringLiteral(
                        "Codex executable observed without verified GUI identity (PID %1).")
                        .arg(entry.identity.pid));
            } else if (related) {
                snapshot.blockers.append(
                    QStringLiteral("Possible external Codex CLI, daemon, or helper (PID %1).")
                        .arg(entry.identity.pid));
            }
        }
        snapshot.blockers.removeDuplicates();
        snapshot.blockers.sort();
        return snapshot;
    }
}

bool processExited(const ProcessIdentity &process)
{
    const auto info = processInfo(process.pid);
    return info ? identityFor(*info) != process : vanished(process.pid);
}

bool requestGuiQuit(const AppBundle &app, const ProcessIdentity &identity)
{
    @autoreleasepool {
        NSRunningApplication *running =
            [NSRunningApplication runningApplicationWithProcessIdentifier:identity.pid];
        if (processExited(identity) || !matchesGui(running, codexBundleId, app) ||
            executableFor(identity.pid) != app.executable || !isSignedCodexProcess(identity.pid)) {
            return false;
        }

        // Signature validation can take time. Refuse if the PID has changed or
        // can no longer be bound to this exact generation before sending Quit.
        const auto info = processInfo(identity.pid);
        return info && identityFor(*info) == identity && !running.terminated && [running terminate];
    }
}

} // namespace probe
