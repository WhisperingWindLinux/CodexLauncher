#include "MacEnvironment.h"

#include "PrivateDirectory.h"

#include <QElapsedTimer>
#include <QScopeGuard>
#include <QThread>
#include <array>
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>

namespace probe {
namespace {

enum class Presence {
    Missing,
    Present,
    Unknown
};

bool childExitedSuccessfully(pid_t child, const QElapsedTimer &deadline)
{
    while (deadline.elapsed() < 1000) {
        int status = 0;
        const auto waited = waitpid(child, &status, WNOHANG);
        if (waited == child) {
            return WIFEXITED(status) && WEXITSTATUS(status) == 0;
        }
        if (waited < 0 && errno != EINTR) {
            return false;
        }
        QThread::msleep(5);
    }
    return false;
}

std::array<FileDescriptor, 2> privatePipe()
{
    std::array<int, 2> ends{};
    if (pipe(ends.data()) != 0) {
        return {FileDescriptor(), FileDescriptor()};
    }

    const FileDescriptor reader(ends[0]);
    const FileDescriptor writer(ends[1]);
    // Keep both ends above stdio, which can be closed by the caller, and
    // ensure accidental exec cannot keep either side open.
    return {FileDescriptor(fcntl(reader.get(), F_DUPFD_CLOEXEC, STDERR_FILENO + 1)),
            FileDescriptor(fcntl(writer.get(), F_DUPFD_CLOEXEC, STDERR_FILENO + 1))};
}

Presence observeLaunchdOutput(FileDescriptor &reader, pid_t child)
{
    // Darwin can report POLLIN at EOF. FIONREAD distinguishes pending bytes
    // without reading them. Only the absence of both bytes and a writer, plus
    // a successful launchctl exit, establishes that the key is missing.
    QElapsedTimer deadline;
    deadline.start();
    pollfd output{reader.get(), POLLIN, 0};
    const int events = poll(&output, 1, 1000);
    int available = 0;
    const bool counted = events > 0 && ioctl(reader.get(), FIONREAD, &available) == 0;
    reader = FileDescriptor();
    const bool finished = childExitedSuccessfully(child, deadline);
    if (counted && available > 0) {
        return Presence::Present;
    }
    if (counted && available == 0 && (output.revents & POLLHUP) != 0 && finished) {
        return Presence::Missing;
    }
    return Presence::Unknown;
}

Presence launchdPresence(const QByteArray &key)
{
    auto [reader, writer] = privatePipe();
    if (!reader.valid() || !writer.valid()) {
        return Presence::Unknown;
    }
    posix_spawn_file_actions_t actions;
    if (posix_spawn_file_actions_init(&actions) != 0) {
        return Presence::Unknown;
    }
    const auto destroyActions = qScopeGuard([&] {
        posix_spawn_file_actions_destroy(&actions);
    });
    if (posix_spawn_file_actions_adddup2(&actions, writer.get(), STDOUT_FILENO) != 0 ||
        posix_spawn_file_actions_addclose(&actions, reader.get()) != 0 ||
        posix_spawn_file_actions_addclose(&actions, writer.get()) != 0 ||
        posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0) != 0) {
        return Presence::Unknown;
    }

    char tool[] = "/bin/launchctl";
    char command[] = "getenv";
    QByteArray variable = key;
    char *arguments[] = {tool, command, variable.data(), nullptr};
    char *environment[] = {nullptr};
    pid_t child = 0;
    if (posix_spawn(&child, tool, &actions, nullptr, arguments, environment) != 0) {
        return Presence::Unknown;
    }
    writer = FileDescriptor();

    return observeLaunchdOutput(reader, child);
}

} // namespace

Result checkLaunchEnvironment(const QStringList &keys)
{
    for (const auto &key : keys) {
        const auto name = key.toLatin1();
        if (qEnvironmentVariableIsSet(name.constData())) {
            return {Outcome::Blocked,
                    QStringLiteral("Conflicting process environment key: %1.").arg(key)};
        }
        const auto presence = launchdPresence(name);
        if (presence == Presence::Present) {
            return {Outcome::Blocked,
                    QStringLiteral("Conflicting launchd environment key: %1.").arg(key)};
        }
        if (presence == Presence::Unknown) {
            return {Outcome::Blocked,
                    QStringLiteral("Cannot verify the launchd environment for %1.").arg(key)};
        }
    }
    return {Outcome::Ok, {}};
}

} // namespace probe
