#include "ProfileManager.h"

#include <QUuid>

namespace {
void report(const ProfileProgress &progress, const QString &stage)
{
    if (progress) {
        progress(stage);
    }
}
} // namespace

ProfileManager::ProfileManager(QString home, StorageOperations operations)
    : storage_(std::move(home), std::move(operations))
{
}

QString ProfileManager::activePath() const
{
    return storage_.activePath();
}

ProfileRegistry ProfileManager::load()
{
    if (!storage_.registryPresent()) {
        storage_.prepareInitialTree();
        const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        const ProfileRegistry initial{id, {{id, "Default"}}, std::nullopt};
        storage_.createContainer(id);
        try {
            storage_.saveRegistry(initial);
        } catch (const ProfileError &error) {
            const QString reason = QString::fromUtf8(error.what());
            try {
                storage_.removeEmptyContainer(id);
            } catch (const ProfileError &cleanup) {
                throw ProfileError(reason + "\n" + QString::fromUtf8(cleanup.what()));
            }
            throw;
        }
    }
    auto registry = storage_.readRegistry();
    storage_.validateLayout(registry);
    return registry;
}

ProfileRegistry ProfileManager::stableRegistry()
{
    auto registry = load();
    if (registry.pendingSwitch) {
        throw ProfileError("An unfinished switch must be recovered before making changes.\n" +
                           switchPaths(registry.pendingSwitch->from, registry.pendingSwitch->to));
    }
    return registry;
}

void ProfileManager::renameProfile(const QString &id, const QString &name,
                                   const ProfileProgress &progress)
{
    auto registry = stableRegistry();
    registry.profile(id);
    const auto trimmed = name.trimmed();
    validateProfileName(trimmed, registry.profiles, id);
    for (auto &profile : registry.profiles) {
        if (profile.id == id) {
            profile.name = trimmed;
        }
    }
    report(progress, "Saving profile list…");
    storage_.saveRegistry(registry);
}

void ProfileManager::switchProfile(const QString &id, const ProfileProgress &progress)
{
    auto registry = stableRegistry();
    registry.profile(id);
    if (registry.activeProfileId == id) {
        return;
    }
    switchRegistered(std::move(registry), id, progress);
}

QString ProfileManager::switchPaths(const QString &from, const QString &to) const
{
    return storage_.activePath() + "\n" + storage_.savedPath(from) + "\n" + storage_.savedPath(to) +
           "\nRegistry: " + storage_.registryPath();
}

void ProfileManager::rollBack(const ProfileRegistry &original, const QString &to, bool fromMoved,
                              bool toMoved)
{
    if (toMoved) {
        storage_.moveDirectory(storage_.activePath(), storage_.savedPath(to));
    }
    if (fromMoved) {
        storage_.moveDirectory(storage_.savedPath(original.activeProfileId), storage_.activePath());
    }
    storage_.saveRegistry(original);
}

void ProfileManager::switchRegistered(ProfileRegistry registry, const QString &id,
                                      const ProfileProgress &progress)
{
    const auto original = registry;
    const auto from = registry.activeProfileId;
    registry.pendingSwitch = {from, id};
    report(progress, "Saving profile list…");
    storage_.saveRegistry(registry);

    bool fromMoved = false;
    bool toMoved = false;
    try {
        report(progress, "Switching profiles…");
        storage_.moveDirectory(storage_.activePath(), storage_.savedPath(from));
        fromMoved = true;
        storage_.moveDirectory(storage_.savedPath(id), storage_.activePath());
        toMoved = true;
        registry.activeProfileId = id;
        registry.pendingSwitch.reset();
        report(progress, "Saving profile list…");
        storage_.saveRegistry(registry);
    } catch (const ProfileError &error) {
        const QString reason = QString::fromUtf8(error.what());
        try {
            rollBack(original, id, fromMoved, toMoved);
        } catch (const ProfileError &rollback) {
            throw ProfileError("Switch unfinished. Do not open Codex until recovery.\n" + reason +
                               "\nRecovery failed: " + QString::fromUtf8(rollback.what()) + "\n" +
                               switchPaths(from, id));
        }
        throw ProfileError("Switch failed; the previous profile was restored.\n" + reason);
    }
}

void ProfileManager::createProfile(const QString &name, const ProfileProgress &progress)
{
    auto registry = stableRegistry();
    const auto trimmed = name.trimmed();
    validateProfileName(trimmed, registry.profiles);
    const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    storage_.createContainer(id);
    try {
        report(progress, "Copying profile…");
        storage_.copyActive(id);
        registry.profiles.append({id, trimmed});
        report(progress, "Saving profile list…");
        storage_.saveRegistry(registry);
    } catch (const ProfileError &error) {
        // A partial copy is left for inspection; startup never registers or deletes it.
        throw ProfileError("Profile was not registered. The original is unchanged.\n" +
                           QString::fromUtf8(error.what()) +
                           "\nUnregistered copy: " + storage_.containerPath(id));
    }
    try {
        switchRegistered(std::move(registry), id, progress);
    } catch (const ProfileError &error) {
        throw ProfileError("Profile created, but not activated.\n" +
                           QString::fromUtf8(error.what()));
    }
}

void ProfileManager::recover(const ProfileProgress &progress)
{
    auto registry = load();
    if (!registry.pendingSwitch) {
        return;
    }
    const auto pending = *registry.pendingSwitch;
    const auto paths = switchPaths(pending.from, pending.to);
    try {
        const bool active = storage_.directoryPresent(storage_.activePath());
        const bool from = storage_.directoryPresent(storage_.savedPath(pending.from));
        const bool to = storage_.directoryPresent(storage_.savedPath(pending.to));
        if (!active && from && to) {
            report(progress, "Restoring previous profile…");
            storage_.moveDirectory(storage_.savedPath(pending.from), storage_.activePath());
        } else if (active && from && !to) {
            registry.activeProfileId = pending.to;
        } else if (!(active && !from && to)) {
            throw ProfileError("Unknown directory state. No automatic recovery was attempted.");
        }
        registry.pendingSwitch.reset();
        report(progress, "Saving profile list…");
        storage_.saveRegistry(registry);
    } catch (const ProfileError &error) {
        throw ProfileError("Recovery unfinished. Do not open Codex.\n" +
                           QString::fromUtf8(error.what()) + "\n" + paths);
    }
}
