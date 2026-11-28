#pragma once

#include "ProbeTypes.h"

namespace probe {

// Uses local process metadata and LaunchServices. Any unreadable live process
// owned by the current user prevents a transition unless it can be classified.
ProcessSnapshot inspectProcesses(const AppBundle &app);
bool processExited(const ProcessIdentity &process);

// Revalidates PID, start time, bundle/executable, and live code signature.
// Requests regular AppKit termination of the selected GUI only.
bool requestGuiQuit(const AppBundle &app, const ProcessIdentity &identity);

} // namespace probe
