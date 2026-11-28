#pragma once

#include "ProbeTypes.h"

#include <functional>

namespace probe {

struct LaunchOperations
{
    std::function<ProcessSnapshot()> inspect;
    std::function<bool(const ProcessIdentity &)> quit;
    std::function<bool(const ProcessIdentity &)> exited;
    std::function<Result()> preflight;
    std::function<OpenResult(int)> open;
};

struct Timeouts
{
    int quitMs = 30000;
    int openMs = 10000;
    int verifyMs = 10000;
    int stableMs = 2000;
    unsigned long pollMs = 200;
};

// The caller holds the transition lock for this entire operation. Quit
// consent authorizes a single graceful request to the known GUI generation.
Result runLaunch(const LaunchOperations &operations, bool confirmQuit,
                 const Timeouts &timeouts = {});

} // namespace probe
