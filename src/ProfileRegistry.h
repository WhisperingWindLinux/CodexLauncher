#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>
#include <optional>
#include <stdexcept>

struct Profile
{
    QString id;
    QString name;
};

struct PendingSwitch
{
    QString from;
    QString to;
};

struct ProfileRegistry
{
    QString activeProfileId;
    QVector<Profile> profiles;
    std::optional<PendingSwitch> pendingSwitch;

    const Profile &profile(const QString &id) const;
};

class ProfileError : public std::runtime_error
{
public:
    explicit ProfileError(const QString &message);
};

// Reject malformed registries rather than supplying defaults or accepting paths as IDs.
ProfileRegistry decodeRegistry(const QByteArray &json);
QByteArray encodeRegistry(const ProfileRegistry &registry);
void validateProfileName(const QString &name, const QVector<Profile> &profiles,
                         const QString &exceptId = {});
