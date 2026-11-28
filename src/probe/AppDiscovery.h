#pragma once

#include "ProbeTypes.h"

namespace probe {

inline const QString codexBundleId = QStringLiteral("com.openai.codex");

// Selects a single canonical installation and verifies the signed bundle.
Result discoverApp(const QString &explicitPath, const QString &home, AppBundle &app);
bool isSignedCodexProcess(int pid);

} // namespace probe
