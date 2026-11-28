#include "LaunchPolicy.h"

namespace probe {

std::optional<LaunchVariant> parseVariant(const QString &name)
{
    if (name == QStringLiteral("standard")) {
        return LaunchVariant::Standard;
    }
    if (name == QStringLiteral("home-only")) {
        return LaunchVariant::HomeOnly;
    }
    if (name == QStringLiteral("home-and-gui")) {
        return LaunchVariant::HomeAndGui;
    }
    if (name == QStringLiteral("home-gui-and-chromium")) {
        return LaunchVariant::HomeGuiAndChromium;
    }
    return std::nullopt;
}

LaunchPlan makeLaunchPlan(LaunchVariant variant, const ProfilePaths &paths)
{
    LaunchPlan plan;
    if (variant == LaunchVariant::Standard) {
        return plan;
    }

    plan.environment.insert(QStringLiteral("CODEX_HOME"), paths.codexHome);
    if (variant != LaunchVariant::HomeOnly) {
        plan.environment.insert(QStringLiteral("CODEX_ELECTRON_USER_DATA_PATH"),
                                paths.electronData);
    }
    if (variant == LaunchVariant::HomeGuiAndChromium) {
        plan.arguments.append(QStringLiteral("--user-data-dir=") + paths.electronData);
    }
    return plan;
}

const QStringList &conflictingEnvironmentKeys()
{
    static const QStringList keys{
        QStringLiteral("CODEX_HOME"),
        QStringLiteral("CODEX_ELECTRON_USER_DATA_PATH"),
        QStringLiteral("CODEX_ELECTRON_CHROMIUM_SWITCHES"),
        QStringLiteral("CODEX_SQLITE_HOME"),
        QStringLiteral("CODEX_CLI_PATH"),
        QStringLiteral("CODEX_ELECTRON_RESOURCES_PATH"),
        QStringLiteral("CODEX_CLI_AUTH_CREDENTIALS_STORE"),
        QStringLiteral("CODEX_API_KEY"),
        QStringLiteral("OPENAI_API_KEY"),
        QStringLiteral("CODEX_ACCESS_TOKEN"),
        QStringLiteral("CHATGPT_BASE_URL"),
        QStringLiteral("OPENAI_BASE_URL"),
        QStringLiteral("CODEX_AUTH_ISSUER"),
        QStringLiteral("CODEX_AUTH_CLIENT_ID"),
        QStringLiteral("CODEX_REFRESH_TOKEN_URL_OVERRIDE"),
        QStringLiteral("CODEX_REVOKE_TOKEN_URL_OVERRIDE"),
        QStringLiteral("CODEX_APP_SERVER_URL"),
        QStringLiteral("CODEX_EXEC_SERVER_URL"),
        QStringLiteral("CODEX_APP_SERVER_SOCKET"),
        QStringLiteral("ELECTRON_RUN_AS_NODE"),
        QStringLiteral("NODE_OPTIONS"),
    };
    return keys;
}

} // namespace probe
