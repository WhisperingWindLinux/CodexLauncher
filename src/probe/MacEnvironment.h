#pragma once

#include "ProbeTypes.h"

namespace probe {

// Rejects known conflicting keys in the caller and the GUI launchd session.
// Credential values are never read. Managed settings remain in place.
Result checkLaunchEnvironment(const QStringList &keys);

} // namespace probe
