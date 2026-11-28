#pragma once

#include "ProfileStorage.h"

using ProfileProgress = std::function<void(const QString &)>;

class ProfileManager
{
public:
    // The home root is explicit: tests must supply a QTemporaryDir, never the real home.
    explicit ProfileManager(QString home, StorageOperations operations = {});

    // Registers an existing .codex in place only on a pristine first run. Never recovers
    // implicitly.
    ProfileRegistry load();
    // Callers obtain the user's closed-Codex confirmation before any mutating operation.
    void renameProfile(const QString &id, const QString &name,
                       const ProfileProgress &progress = {});
    void switchProfile(const QString &id, const ProfileProgress &progress = {});
    void createProfile(const QString &name, const ProfileProgress &progress = {});
    // Resolves only the three documented presence patterns. Unknown states remain untouched.
    void recover(const ProfileProgress &progress = {});

    QString activePath() const;

private:
    ProfileRegistry stableRegistry();
    void switchRegistered(ProfileRegistry registry, const QString &id,
                          const ProfileProgress &progress);
    void rollBack(const ProfileRegistry &original, const QString &to, bool fromMoved, bool toMoved);
    QString switchPaths(const QString &from, const QString &to) const;

    ProfileStorage storage_;
};
