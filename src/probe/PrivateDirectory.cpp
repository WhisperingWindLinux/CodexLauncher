#include "PrivateDirectory.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <memory>
#include <sys/acl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace probe {
namespace {

constexpr int directoryFlags = O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW;

bool hasNoExtendedAccess(int directory)
{
    const acl_t acl = acl_get_fd_np(directory, ACL_TYPE_EXTENDED);
    if (!acl) {
        return errno == ENOENT;
    }
    acl_entry_t entry = nullptr;
    errno = 0;
    const int result = acl_get_entry(acl, ACL_FIRST_ENTRY, &entry);
    const int error = errno;
    acl_free(acl);
    return result == -1 && (error == EINVAL || error == ENOENT);
}

bool privateDirectory(const struct stat &metadata)
{
    return S_ISDIR(metadata.st_mode) && metadata.st_uid == getuid() &&
           (metadata.st_mode & ALLPERMS) == 0700;
}

// Bound recursion on profile data supplied by another process. A mount or
// linked file could cause Chromium to touch data outside the selected profile.
bool verifyTree(int directory, dev_t device, int depth);

bool verifyEntry(int directory, const QByteArray &name, dev_t device, int depth)
{
    struct stat metadata = {};

    if (fstatat(directory, name.constData(), &metadata, AT_SYMLINK_NOFOLLOW) != 0 ||
        metadata.st_dev != device || metadata.st_uid != getuid()) {
        return false;
    }
    if (S_ISREG(metadata.st_mode)) {
        return metadata.st_nlink == 1;
    }
    if (!S_ISDIR(metadata.st_mode)) {
        return false;
    }

    const FileDescriptor child(openat(directory, name.constData(), directoryFlags));

    struct stat opened = {};

    return child.valid() && fstat(child.get(), &opened) == 0 && opened.st_dev == device &&
           opened.st_ino == metadata.st_ino && verifyTree(child.get(), device, depth + 1);
}

bool verifyTree(int directory, dev_t device, int depth)
{
    if (depth > 64) {
        return false;
    }

    const int copy = fcntl(directory, F_DUPFD_CLOEXEC, 0);
    if (copy < 0) {
        return false;
    }

    std::unique_ptr<DIR, decltype(&closedir)> entries(fdopendir(copy), closedir);
    if (!entries) {
        close(copy);
        return false;
    }

    for (;;) {
        errno = 0;
        const dirent *entry = readdir(entries.get());
        if (!entry) {
            return errno == 0;
        }
        const QByteArray name(entry->d_name);
        if (name != "." && name != ".." && !verifyEntry(directory, name, device, depth)) {
            return false;
        }
    }
}

} // namespace

FileDescriptor::FileDescriptor(int descriptor) : descriptor_(descriptor)
{
}

FileDescriptor::~FileDescriptor()
{
    if (valid()) {
        close(descriptor_);
    }
}

FileDescriptor::FileDescriptor(FileDescriptor &&other) noexcept
    : descriptor_(std::exchange(other.descriptor_, -1))
{
}

FileDescriptor &FileDescriptor::operator=(FileDescriptor &&other) noexcept
{
    FileDescriptor replacement(std::move(other));
    std::swap(descriptor_, replacement.descriptor_);
    return *this;
}

int FileDescriptor::get() const
{
    return descriptor_;
}

bool FileDescriptor::valid() const
{
    return descriptor_ >= 0;
}

FileDescriptor openPrivateDirectory(int parent, const QByteArray &name)
{
    FileDescriptor directory(openat(parent, name.constData(), directoryFlags));

    struct stat metadata = {};

    if (!directory.valid() || fstat(directory.get(), &metadata) != 0 ||
        !privateDirectory(metadata) || !hasNoExtendedAccess(directory.get())) {
        return FileDescriptor();
    }
    return directory;
}

FileDescriptor createPrivateDirectory(int parent, const QByteArray &name)
{
    if (mkdirat(parent, name.constData(), 0700) != 0) {
        return FileDescriptor();
    }
    return openPrivateDirectory(parent, name);
}

FileDescriptor openCanonicalHome(const QString &home)
{
    if (!QDir::isAbsolutePath(home) || home == QStringLiteral("/") ||
        QFileInfo(home).canonicalFilePath() != home) {
        return FileDescriptor();
    }

    FileDescriptor directory(open(QFile::encodeName(home).constData(), directoryFlags));

    struct stat metadata = {};

    if (!directory.valid() || fstat(directory.get(), &metadata) != 0 ||
        metadata.st_uid != getuid() || (metadata.st_mode & (S_IWGRP | S_IWOTH)) != 0) {
        return FileDescriptor();
    }
    return directory;
}

bool verifyPrivateTree(int directory)
{
    struct stat metadata = {};

    return fstat(directory, &metadata) == 0 && verifyTree(directory, metadata.st_dev, 0);
}

} // namespace probe
