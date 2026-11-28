#include "ProfileRegistry.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QUuid>

namespace {
bool validId(const QString &id)
{
    const QUuid uuid(id);
    return !uuid.isNull() && uuid.toString(QUuid::WithoutBraces) == id;
}

void validateRegistry(const ProfileRegistry &registry)
{
    QSet<QString> ids;
    QVector<Profile> preceding;
    for (const auto &profile : registry.profiles) {
        if (!validId(profile.id) || ids.contains(profile.id)) {
            throw ProfileError("Invalid or duplicate profile UUID in profiles.json.");
        }
        validateProfileName(profile.name, preceding);
        preceding.append(profile);
        ids.insert(profile.id);
    }
    if (!ids.contains(registry.activeProfileId)) {
        throw ProfileError("The active profile is missing from profiles.json.");
    }
    if (registry.pendingSwitch) {
        const auto &pending = *registry.pendingSwitch;
        if (pending.from != registry.activeProfileId || pending.from == pending.to ||
            !ids.contains(pending.to)) {
            throw ProfileError("Invalid pendingSwitch in profiles.json.");
        }
    }
}
} // namespace

ProfileError::ProfileError(const QString &message) : std::runtime_error(message.toStdString())
{
}

const Profile &ProfileRegistry::profile(const QString &id) const
{
    for (const auto &entry : profiles) {
        if (entry.id == id) {
            return entry;
        }
    }
    throw ProfileError("The selected profile no longer exists.");
}

void validateProfileName(const QString &name, const QVector<Profile> &profiles,
                         const QString &exceptId)
{
    if (name.trimmed().isEmpty()) {
        throw ProfileError("Profile name must not be empty.");
    }
    for (const auto character : name) {
        if (character.category() == QChar::Other_Control ||
            character.category() == QChar::Separator_Line ||
            character.category() == QChar::Separator_Paragraph) {
            throw ProfileError("Profile name must not contain control characters or line breaks.");
        }
    }
    for (const auto &profile : profiles) {
        if (profile.id != exceptId && profile.name.toCaseFolded() == name.toCaseFolded()) {
            throw ProfileError("A profile with this name already exists.");
        }
    }
}

ProfileRegistry decodeRegistry(const QByteArray &json)
{
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(json, &error);
    const auto object = document.object();
    if (error.error != QJsonParseError::NoError || !document.isObject() ||
        object.value("version").toDouble(-1) != 1 || !object.value("profiles").isArray() ||
        !object.value("activeProfileId").isString()) {
        throw ProfileError(
            "Invalid profiles.json (expected registry version 1). Nothing was reset.");
    }
    ProfileRegistry registry;
    registry.activeProfileId = object.value("activeProfileId").toString();
    for (const auto &value : object.value("profiles").toArray()) {
        const auto profile = value.toObject();
        if (!profile.value("id").isString() || !profile.value("name").isString()) {
            throw ProfileError("Invalid profile entry in profiles.json.");
        }
        registry.profiles.append(
            {profile.value("id").toString(), profile.value("name").toString()});
    }
    if (object.contains("pendingSwitch")) {
        const auto value = object.value("pendingSwitch");
        const auto pending = value.toObject();
        if (!value.isObject() || !pending.value("from").isString() ||
            !pending.value("to").isString()) {
            throw ProfileError("Invalid pendingSwitch in profiles.json.");
        }
        registry.pendingSwitch = {pending.value("from").toString(), pending.value("to").toString()};
    }
    validateRegistry(registry);
    return registry;
}

QByteArray encodeRegistry(const ProfileRegistry &registry)
{
    validateRegistry(registry);
    QJsonArray profiles;
    for (const auto &profile : registry.profiles) {
        profiles.append(QJsonObject{{"id", profile.id}, {"name", profile.name}});
    }
    QJsonObject object{
        {"version", 1}, {"activeProfileId", registry.activeProfileId}, {"profiles", profiles}};
    if (registry.pendingSwitch) {
        object.insert("pendingSwitch", QJsonObject{{"from", registry.pendingSwitch->from},
                                                   {"to", registry.pendingSwitch->to}});
    }
    return QJsonDocument(object).toJson();
}
