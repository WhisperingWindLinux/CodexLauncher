#pragma once

#include "ProbeTypes.h"

namespace probe {

// A single LaunchServices request, with no forced new instance or substitution.
// The callback identifies a candidate process. Ownership/readiness checks are
// performed by the caller before accepting it.
OpenResult openWithWorkspace(const QString &bundle, const LaunchPlan &plan, int timeoutMs);

} // namespace probe
