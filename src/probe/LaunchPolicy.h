#pragma once

#include "ProfilePaths.h"

namespace probe {

enum class LaunchVariant {
    Standard,
    HomeOnly,
    HomeAndGui,
    HomeGuiAndChromium
};

std::optional<LaunchVariant> parseVariant(const QString &name);
LaunchPlan makeLaunchPlan(LaunchVariant variant, const ProfilePaths &paths);
const QStringList &conflictingEnvironmentKeys();

} // namespace probe
