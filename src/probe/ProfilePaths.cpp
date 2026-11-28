#include "ProfilePaths.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUuid>
#include <cerrno>
#include <fcntl.h>
#include <pwd.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace probe {
namespace {

FileDescriptor openOrCreate(int parent, const QByteArray &name, bool create)
{
    if (create && mkdirat(parent, name.constData(), 0700) != 0 && errno != EEXIST) {
        return FileDescriptor();
    }
    return openPrivateDirectory(parent, name);
}

bool sameVolume(int parent, int child)
{
    struct stat parentMetadata = {};

    struct stat childMetadata = {};

    return fstat(parent, &parentMetadata) == 0 && fstat(child, &childMetadata) == 0 &&
           parentMetadata.st_dev == childMetadata.st_dev &&
           parentMetadata.st_ino != childMetadata.st_ino;
}

bool namesVerifiedDirectory(const QString &path, int descriptor)
{
    struct stat opened = {};
    struct stat named = {};
    return QFileInfo(path).canonicalFilePath() == path && fstat(descriptor, &opened) == 0 &&
           lstat(QFile::encodeName(path).constData(), &named) == 0 && S_ISDIR(named.st_mode) &&
           opened.st_dev == named.st_dev && opened.st_ino == named.st_ino;
}

FileDescriptor openProbeRoot(const QString &home, bool create)
{
    const auto homeDirectory = openCanonicalHome(home);
    const auto launcher = openOrCreate(homeDirectory.get(), ".codex-launcher", create);
    if (!sameVolume(homeDirectory.get(), launcher.get())) {
        return FileDescriptor();
    }
    auto root = openOrCreate(launcher.get(), "probe", create);
    if (!sameVolume(launcher.get(), root.get())) {
        return FileDescriptor();
    }
    return root;
}

bool createProfile(int profiles, const QString &id)
{
    const auto profile = createPrivateDirectory(profiles, id.toLatin1());
    const auto codex = createPrivateDirectory(profile.get(), "codex-home");
    const auto electron = createPrivateDirectory(profile.get(), "electron-data");
    return codex.valid() && electron.valid();
}

bool entryMissing(const QString &path)
{
    struct stat metadata = {};

    return lstat(QFile::encodeName(path).constData(), &metadata) != 0 && errno == ENOENT;
}

} // namespace

QString systemHome()
{
    if (getuid() == 0 || geteuid() != getuid()) {
        return {};
    }
    const struct passwd *account = getpwuid(getuid());
    return account && account->pw_dir ? QFile::decodeName(account->pw_dir) : QString();
}

QString diagnosticPath(const QString &path, const QString &home)
{
    if (!home.isEmpty() && (path == home || path.startsWith(home + u'/'))) {
        return QStringLiteral("$HOME") + path.mid(home.size());
    }
    // Custom bundle locations can contain account, volume, or project names.
    if (path.startsWith(QStringLiteral("/Applications/"))) {
        return QStringLiteral("/Applications/") + QFileInfo(path).fileName();
    }
    return QStringLiteral("<custom path>");
}

bool isUuid(const QString &value)
{
    const QUuid id(value);
    return !id.isNull() && id.toString(QUuid::WithoutBraces) == value;
}

Result prepareRun(const QString &home, PreparedRun &run)
{
    const auto root = openProbeRoot(home, true);
    if (!root.valid()) {
        return {Outcome::Blocked, QStringLiteral("Cannot open the private probe root.")};
    }

    PreparedRun next{QUuid::createUuid().toString(QUuid::WithoutBraces),
                     {QUuid::createUuid().toString(QUuid::WithoutBraces),
                      QUuid::createUuid().toString(QUuid::WithoutBraces)}};
    const auto folder = createPrivateDirectory(root.get(), next.id.toLatin1());
    const auto profiles = createPrivateDirectory(folder.get(), "profiles");
    if (!profiles.valid()) {
        return {Outcome::Blocked, QStringLiteral("Cannot create a new private run.")};
    }
    for (const auto &id : next.profiles) {
        if (!createProfile(profiles.get(), id)) {
            return {Outcome::Blocked, QStringLiteral("Cannot create both private profiles.")};
        }
    }

    // Commit marker is created last so a partial preparation cannot become a target.
    if (!createPrivateDirectory(folder.get(), "diagnostics").valid()) {
        return {Outcome::Blocked, QStringLiteral("Cannot complete private run preparation.")};
    }
    run = next;
    return {Outcome::Ok, QStringLiteral("Prepared two empty profiles.")};
}

Result resolveProfile(const QString &home, const QString &run, const QString &profile,
                      ProfilePaths &paths)
{
    if (!isUuid(run) || !isUuid(profile)) {
        return {Outcome::UsageError, QStringLiteral("Expected lowercase run and profile UUIDs.")};
    }

    const auto root = openProbeRoot(home, false);
    const auto folder = openPrivateDirectory(root.get(), run.toLatin1());
    const auto completed = openPrivateDirectory(folder.get(), "diagnostics");
    const auto profiles = openPrivateDirectory(folder.get(), "profiles");
    const auto entry = openPrivateDirectory(profiles.get(), profile.toLatin1());
    const auto codex = openPrivateDirectory(entry.get(), "codex-home");
    const auto electron = openPrivateDirectory(entry.get(), "electron-data");
    if (!completed.valid() || !sameVolume(root.get(), folder.get()) ||
        !sameVolume(folder.get(), profiles.get()) || !sameVolume(profiles.get(), entry.get()) ||
        !sameVolume(entry.get(), codex.get()) || !sameVolume(entry.get(), electron.get()) ||
        !sameVolume(codex.get(), electron.get()) || !verifyPrivateTree(codex.get()) ||
        !verifyPrivateTree(electron.get())) {
        return {Outcome::Blocked,
                QStringLiteral("Missing or unsafe profile directories or entries.")};
    }

    const auto base = home + QStringLiteral("/.codex-launcher/probe/") + run +
                      QStringLiteral("/profiles/") + profile;
    paths = {base + QStringLiteral("/codex-home"), base + QStringLiteral("/electron-data")};
    // The transport consumes paths. Ensure the names still resolve to the verified layout.
    if (!namesVerifiedDirectory(paths.codexHome, codex.get()) ||
        !namesVerifiedDirectory(paths.electronData, electron.get())) {
        return {Outcome::Blocked, QStringLiteral("Profile paths changed during validation.")};
    }
    return {Outcome::Ok, {}};
}

Result checkDisposableAccount(const QString &home)
{
    if (!openCanonicalHome(home).valid()) {
        return {Outcome::Blocked, QStringLiteral("Cannot verify the current account home.")};
    }
    for (const auto &suffix :
         {QStringLiteral("/.codex"), QStringLiteral("/Library/Application Support/Codex"),
          QStringLiteral("/Library/Application Support/ChatGPT")}) {
        if (!entryMissing(home + suffix)) {
            return {Outcome::Blocked,
                    QStringLiteral("Default Codex or ChatGPT storage is present or inaccessible. "
                                   "Use a fresh disposable macOS account.")};
        }
    }
    return {Outcome::Ok, {}};
}

Result acquireTransition(const QString &home, FileDescriptor &lease)
{
    const auto root = openProbeRoot(home, true);
    if (!root.valid()) {
        return {Outcome::Blocked, QStringLiteral("Cannot open the private launch lock directory.")};
    }

    FileDescriptor lock(openat(root.get(), "transition.lock",
                               O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0600));

    struct stat metadata = {};

    if (!lock.valid() || fstat(lock.get(), &metadata) != 0 || !S_ISREG(metadata.st_mode) ||
        (metadata.st_mode & ALLPERMS) != 0600 || metadata.st_uid != getuid() ||
        metadata.st_nlink != 1 || metadata.st_size != 0) {
        return {Outcome::Blocked, QStringLiteral("The launch lock is unsafe or inaccessible.")};
    }
    if (flock(lock.get(), LOCK_EX | LOCK_NB) != 0) {
        return {Outcome::Blocked,
                QStringLiteral("Cannot acquire the lock; another launch may be active.")};
    }
    lease = std::move(lock);
    return {Outcome::Ok, {}};
}

} // namespace probe
