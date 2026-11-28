#include "LaunchProbe.h"

#include <QElapsedTimer>
#include <QThread>
#include <sys/time.h>

namespace probe {
namespace {

qint64 wallTimeMicroseconds()
{
    timeval epoch{};
    gettimeofday(&epoch, nullptr);
    return static_cast<qint64>(epoch.tv_sec) * 1000000 + epoch.tv_usec;
}

bool allExited(const LaunchOperations &operations, const QList<ProcessIdentity> &processes)
{
    for (const auto &process : processes) {
        if (!operations.exited(process)) {
            return false;
        }
    }
    return true;
}

Result waitForQuit(const LaunchOperations &operations, const ProcessSnapshot &initial,
                   const Timeouts &timeouts)
{
    if (!operations.quit(*initial.gui)) {
        return {Outcome::Blocked, QStringLiteral("The verified GUI could not be asked to quit.")};
    }

    QList<ProcessIdentity> previouslyAttached = initial.companions;
    QElapsedTimer deadline;
    deadline.start();
    do {
        const auto current = operations.inspect();
        if (current.gui && current.gui != initial.gui) {
            return {Outcome::Blocked, QStringLiteral("A different GUI appeared during Quit.")};
        }
        for (const auto &companion : current.companions) {
            if (!previouslyAttached.contains(companion)) {
                previouslyAttached.append(companion);
            }
        }
        if (!current.gui && current.blockers.isEmpty() && operations.exited(*initial.gui) &&
            allExited(operations, previouslyAttached)) {
            return {Outcome::Ok, {}};
        }
        QThread::msleep(timeouts.pollMs);
    } while (deadline.elapsed() < timeouts.quitMs);

    return {Outcome::Blocked,
            QStringLiteral("Quit timed out or conflicting processes remain. Inspect with status.")};
}

Result verifyStartup(const LaunchOperations &operations, const Timeouts &timeouts, int pid,
                     qint64 requestedAt)
{
    QElapsedTimer deadline;
    QElapsedTimer stable;
    std::optional<ProcessIdentity> observed;
    deadline.start();
    do {
        const auto current = operations.inspect();
        if (!current.blockers.isEmpty()) {
            return {Outcome::Unknown, current.blockers.join(u' ')};
        }
        if (current.gui) {
            const auto &gui = *current.gui;
            if (gui.pid != pid || gui.startMicroseconds < requestedAt ||
                (observed && gui != *observed)) {
                return {Outcome::Unknown,
                        QStringLiteral("Launch did not identify a new, unique GUI.")};
            }
            if (!observed) {
                observed = gui;
                stable.start();
            }
            if (stable.elapsed() >= timeouts.stableMs) {
                return {Outcome::ProcessStartedProfileUnverified,
                        QStringLiteral("ProcessStartedProfileUnverified: PID %1. "
                                       "Verify storage and account in the official UI.")
                            .arg(pid)};
            }
        } else if (observed) {
            return {Outcome::Failed,
                    QStringLiteral("The new GUI disappeared before startup settled.")};
        }
        QThread::msleep(timeouts.pollMs);
    } while (deadline.elapsed() < timeouts.verifyMs);

    return {Outcome::Unknown, QStringLiteral("Could not confirm a stable new GUI before timeout.")};
}

Result handleExistingGui(const LaunchOperations &operations, bool confirmQuit,
                         const ProcessSnapshot &current, const Timeouts &timeouts)
{
    if (!current.blockers.isEmpty()) {
        return {Outcome::Blocked, current.blockers.join(u' ')};
    }
    if (!current.gui) {
        return {Outcome::Ok, {}};
    }
    if (!confirmQuit) {
        return {Outcome::Blocked,
                QStringLiteral("Codex is running. Quit it or explicitly consent to Quit.")};
    }
    return waitForQuit(operations, current, timeouts);
}

} // namespace

Result runLaunch(const LaunchOperations &operations, bool confirmQuit, const Timeouts &timeouts)
{
    // Validate the destination before asking a running application to exit.
    const auto preflight = operations.preflight();
    if (preflight.outcome != Outcome::Ok) {
        return preflight;
    }
    const auto initial = operations.inspect();
    const auto quit = handleExistingGui(operations, confirmQuit, initial, timeouts);
    if (quit.outcome != Outcome::Ok) {
        return quit;
    }
    if (initial.gui) {
        const auto revalidate = operations.preflight();
        if (revalidate.outcome != Outcome::Ok) {
            return revalidate;
        }
    }

    const auto last = operations.inspect();
    if (last.gui || !last.blockers.isEmpty()) {
        return {Outcome::Blocked,
                QStringLiteral("Process state changed before launch. ") + last.blockers.join(u' ')};
    }

    const auto requestedAt = wallTimeMicroseconds();
    const auto requested = operations.open(timeouts.openMs);
    if (requested.result.outcome == Outcome::Failed) {
        const auto afterFailure = operations.inspect();
        if (afterFailure.gui || !afterFailure.blockers.isEmpty()) {
            return {Outcome::Unknown,
                    QStringLiteral("LaunchServices failed and process state changed.")};
        }
    }
    if (requested.result.outcome != Outcome::Ok) {
        return requested.result;
    }
    return verifyStartup(operations, timeouts, requested.pid, requestedAt);
}

} // namespace probe
