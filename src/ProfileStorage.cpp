#include "ProfileStorage.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QUuid>
#include <cerrno>
#include <copyfile.h>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {
[[noreturn]] void fileError(const QString &action, const QString &path)
{
    const int error = errno;
    throw ProfileError(action + ": " + path + "\n" + QString::fromLocal8Bit(strerror(error)));
}

std::optional<mode_t> entryMode(const QString &path)
{
    struct stat info = {};

    if (lstat(QFile::encodeName(path).constData(), &info) == 0) {
        return info.st_mode;
    }
    if (errno == ENOENT) {
        return std::nullopt;
    }
    fileError("Cannot inspect path", path);
}

void requireDirectory(const QString &path)
{
    const auto mode = entryMode(path);
    if (!mode || !S_ISDIR(*mode)) {
        throw ProfileError("Expected a real directory (no symlink): " + path);
    }
}

void requireAbsent(const QString &path)
{
    if (entryMode(path)) {
        throw ProfileError("Destination already exists; nothing will be overwritten: " + path);
    }
}

void makePrivateDirectory(const QString &path)
{
    requireAbsent(path);
    if (mkdir(QFile::encodeName(path).constData(), 0700) != 0) {
        fileError("Cannot create private directory", path);
    }
}

QStringList entries(const QString &path)
{
    // QDir alone can report an empty list for an unreadable directory.
    if (access(QFile::encodeName(path).constData(), R_OK | X_OK) != 0) {
        fileError("Cannot read directory", path);
    }
    return QDir(path).entryList(QDir::AllEntries | QDir::Hidden | QDir::System |
                                QDir::NoDotAndDotDot);
}

int copyStatus(int what, int stage, copyfile_state_t, const char *source, const char *, void *)
{
    if (stage == COPYFILE_ERR) {
        return COPYFILE_QUIT;
    }
    if (what == COPYFILE_RECURSE_FILE && stage == COPYFILE_START) {
        struct stat info = {};

        if (lstat(source, &info) != 0) {
            return COPYFILE_QUIT;
        }
        if (!S_ISREG(info.st_mode) && !S_ISLNK(info.st_mode)) {
            return COPYFILE_SKIP;
        }
    }
    return COPYFILE_CONTINUE;
}

void removeFileAuthorization(const QString &copy)
{
    for (const auto &name : {QStringLiteral("auth.json"), QStringLiteral("auth.json.bak")}) {
        const QString path = copy + "/" + name;
        if (entryMode(path) && unlink(QFile::encodeName(path).constData()) != 0) {
            // unlink removes the entry itself, including a symlink, never its external target.
            fileError("Cannot remove copied file authorization", path);
        }
    }
}
} // namespace

void ProfileFiles::atomicWrite(const QString &path, const QByteArray &data)
{
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) ||
        !file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) ||
        file.write(data) != data.size() || !file.commit()) {
        throw ProfileError("Cannot save profile list: " + path + "\n" + file.errorString());
    }
}

void ProfileFiles::moveExclusive(const QString &source, const QString &destination)
{
    // RENAME_EXCL is atomic and never falls back to copying, including across volumes.
    if (renameatx_np(AT_FDCWD, QFile::encodeName(source).constData(), AT_FDCWD,
                     QFile::encodeName(destination).constData(), RENAME_EXCL) != 0) {
        fileError("Cannot move " + source + " to", destination);
    }
}

ProfileStorage::ProfileStorage(QString home, StorageOperations operations)
    : home_(QDir::cleanPath(std::move(home))), operations_(std::move(operations))
{
    if (!QDir::isAbsolutePath(home_)) {
        throw ProfileError("The home directory must be an absolute path.");
    }
}

QString ProfileStorage::activePath() const
{
    return home_ + "/.codex";
}

QString ProfileStorage::rootPath() const
{
    return home_ + "/.codex-profile-manager";
}

QString ProfileStorage::profilesPath() const
{
    return rootPath() + "/profiles";
}

QString ProfileStorage::registryPath() const
{
    return rootPath() + "/profiles.json";
}

QString ProfileStorage::containerPath(const QString &id) const
{
    const QUuid uuid(id);
    if (uuid.isNull() || uuid.toString(QUuid::WithoutBraces) != id) {
        throw ProfileError("Invalid profile UUID.");
    }
    return profilesPath() + "/" + id;
}

QString ProfileStorage::savedPath(const QString &id) const
{
    return containerPath(id) + "/.codex";
}

bool ProfileStorage::directoryPresent(const QString &path) const
{
    const auto mode = entryMode(path);
    if (mode && !S_ISDIR(*mode)) {
        throw ProfileError("Expected a real directory (no symlink): " + path);
    }
    return mode.has_value();
}

bool ProfileStorage::registryPresent() const
{
    for (const auto &path : {rootPath(), profilesPath()}) {
        directoryPresent(path);
    }
    const auto mode = entryMode(registryPath());
    if (mode && !S_ISREG(*mode)) {
        throw ProfileError("Expected a regular registry file (no symlink): " + registryPath());
    }
    return mode.has_value();
}

void ProfileStorage::checkRoots() const
{
    requireDirectory(rootPath());
    requireDirectory(profilesPath());
    registryPresent();
    directoryPresent(activePath());
}

void ProfileStorage::prepareInitialTree()
{
    if (!directoryPresent(activePath())) {
        throw ProfileError("Start Codex first to create the initial profile (~/.codex).");
    }
    if (directoryPresent(rootPath())) {
        auto contents = entries(rootPath());
        contents.removeOne("profiles");
        if (!contents.isEmpty() ||
            (directoryPresent(profilesPath()) && !entries(profilesPath()).isEmpty())) {
            throw ProfileError(
                "Unregistered data without a valid registry. Nothing was removed.\n" + rootPath());
        }
    } else {
        makePrivateDirectory(rootPath());
    }
    if (!directoryPresent(profilesPath())) {
        makePrivateDirectory(profilesPath());
    }
}

void ProfileStorage::createContainer(const QString &id)
{
    checkRoots();
    makePrivateDirectory(containerPath(id));
}

void ProfileStorage::removeEmptyContainer(const QString &id)
{
    checkRoots();
    requireDirectory(containerPath(id));
    if (rmdir(QFile::encodeName(containerPath(id)).constData()) != 0) {
        fileError("Cannot remove empty container", containerPath(id));
    }
}

void ProfileStorage::validateLayout(const ProfileRegistry &registry) const
{
    checkRoots();
    const bool activePresent = directoryPresent(activePath());
    if (!registry.pendingSwitch && !activePresent) {
        throw ProfileError("The active directory is missing: " + activePath());
    }
    for (const auto &profile : registry.profiles) {
        requireDirectory(containerPath(profile.id));
        auto contents = entries(containerPath(profile.id));
        contents.removeOne(".codex");
        if (!contents.isEmpty()) {
            throw ProfileError("Unexpected data in profile container. Nothing was removed.\n" +
                               containerPath(profile.id));
        }
        const bool savedPresent = directoryPresent(savedPath(profile.id));
        if (registry.pendingSwitch && (profile.id == registry.pendingSwitch->from ||
                                       profile.id == registry.pendingSwitch->to)) {
            continue;
        }
        if (savedPresent == (profile.id == registry.activeProfileId)) {
            throw ProfileError("Profile directories disagree with the registry:\n" + activePath() +
                               "\n" + savedPath(profile.id));
        }
    }
}

ProfileRegistry ProfileStorage::readRegistry() const
{
    checkRoots();
    QFile file(registryPath());
    if (!file.open(QIODevice::ReadOnly)) {
        throw ProfileError("Cannot read profile list: " + registryPath() + "\n" +
                           file.errorString());
    }
    const auto data = file.readAll();
    if (file.error() != QFileDevice::NoError) {
        throw ProfileError("Cannot read profile list: " + file.errorString());
    }
    return decodeRegistry(data);
}

void ProfileStorage::saveRegistry(const ProfileRegistry &registry)
{
    checkRoots();
    operations_.save(registryPath(), encodeRegistry(registry));
}

void ProfileStorage::moveDirectory(const QString &source, const QString &destination)
{
    checkRoots();
    requireDirectory(QFileInfo(source).absolutePath());
    requireDirectory(QFileInfo(destination).absolutePath());
    requireDirectory(source);
    requireAbsent(destination);
    operations_.move(source, destination);
}

void ProfileStorage::copyActive(const QString &id)
{
    checkRoots();
    requireDirectory(activePath());
    requireDirectory(containerPath(id));
    const auto destination = savedPath(id);
    requireAbsent(destination);
    std::unique_ptr<struct _copyfile_state, decltype(&copyfile_state_free)> state(
        copyfile_state_alloc(), copyfile_state_free);
    if (!state || copyfile_state_set(state.get(), COPYFILE_STATE_STATUS_CB,
                                     reinterpret_cast<void *>(copyStatus)) != 0) {
        throw ProfileError("Cannot initialize profile copy.");
    }
    if (copyfile(QFile::encodeName(activePath()).constData(),
                 QFile::encodeName(destination).constData(), state.get(),
                 COPYFILE_RECURSIVE | COPYFILE_EXCL | COPYFILE_NOFOLLOW | COPYFILE_STAT |
                     COPYFILE_DATA) != 0) {
        fileError("Cannot copy profile to", destination);
    }
    removeFileAuthorization(destination);
}
