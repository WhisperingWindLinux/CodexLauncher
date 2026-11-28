#pragma once

#include "ProfileRegistry.h"

#include <functional>

namespace ProfileFiles {
void atomicWrite(const QString &path, const QByteArray &data);
void moveExclusive(const QString &source, const QString &destination);
} // namespace ProfileFiles

// Only these two operations need substitution to exercise failures between transaction steps.
struct StorageOperations
{
    std::function<void(const QString &, const QByteArray &)> save = ProfileFiles::atomicWrite;
    std::function<void(const QString &, const QString &)> move = ProfileFiles::moveExclusive;
};

class ProfileStorage
{
public:
    explicit ProfileStorage(QString home, StorageOperations operations = {});

    QString activePath() const;
    QString rootPath() const;
    QString profilesPath() const;
    QString registryPath() const;
    QString containerPath(const QString &id) const;
    QString savedPath(const QString &id) const;

    // All type checks use lstat: dangling symlinks are entries, never free destinations.
    bool directoryPresent(const QString &path) const;
    bool registryPresent() const;
    void prepareInitialTree();
    void createContainer(const QString &id);
    void removeEmptyContainer(const QString &id);
    void validateLayout(const ProfileRegistry &registry) const;
    ProfileRegistry readRegistry() const;
    void saveRegistry(const ProfileRegistry &registry);
    void moveDirectory(const QString &source, const QString &destination);
    // Copies symlinks as entries; skips special runtime entries; never modifies the source.
    void copyActive(const QString &id);

private:
    void checkRoots() const;

    QString home_;
    StorageOperations operations_;
};
