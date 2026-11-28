#include "AppDiscovery.h"
#include "LaunchPolicy.h"
#include "LaunchProbe.h"
#include "MacEnvironment.h"
#include "MacLaunch.h"
#include "ProcessInspection.h"
#include "ProfilePaths.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QFileInfo>
#include <QTextStream>

namespace probe {
namespace {

struct Options
{
    QCommandLineOption app{QStringLiteral("app"), QStringLiteral("Select a bundle explicitly."),
                           QStringLiteral("bundle")};
    QCommandLineOption run{QStringLiteral("run"), QStringLiteral("Prepared run UUID."),
                           QStringLiteral("uuid")};
    QCommandLineOption profile{QStringLiteral("profile"), QStringLiteral("Profile UUID or main."),
                               QStringLiteral("uuid|main")};
    QCommandLineOption variant{QStringLiteral("variant"),
                               QStringLiteral("Research launch variant."),
                               QStringLiteral("variant"), QStringLiteral("home-gui-and-chromium")};
    QCommandLineOption dryRun{QStringLiteral("dry-run"),
                              QStringLiteral("Print the read-only plan.")};
    QCommandLineOption confirmQuit{
        QStringLiteral("confirm-quit"),
        QStringLiteral("Request Quit of the verified GUI. Pending work may be interrupted.")};
    QCommandLineOption confirmMain{
        QStringLiteral("confirm-main"),
        QStringLiteral("Owner consents to a standard main profile launch.")};
    QCommandLineOption confirmDisposable{
        QStringLiteral("confirm-disposable-account"),
        QStringLiteral("Confirm this is a disposable macOS user.")};
    QCommandLineOption confirmValidatedSwitch{
        QStringLiteral("confirm-validated-switch"),
        QStringLiteral("Owner consents to a tested A/B switch on the main macOS user."),
        QStringLiteral("validated-build")};
    QCommandLineOption quitTimeout{QStringLiteral("quit-timeout"),
                                   QStringLiteral("Quit timeout in seconds (1–120)."),
                                   QStringLiteral("seconds"), QStringLiteral("30")};
};

struct LaunchOptions
{
    bool main = false;
    bool dryRun = false;
    bool confirmQuit = false;
    QString validatedSwitchBuild;
    QString run;
    QString profile;
    LaunchVariant variant = LaunchVariant::Standard;
    Timeouts timeouts;
};

Result usageError(const QString &message)
{
    return {Outcome::UsageError, message};
}

QList<QCommandLineOption> launchOptions(const Options &options)
{
    return {options.run,
            options.profile,
            options.variant,
            options.dryRun,
            options.confirmQuit,
            options.confirmMain,
            options.confirmDisposable,
            options.confirmValidatedSwitch,
            options.quitTimeout};
}

bool anySet(const QCommandLineParser &parser, const QList<QCommandLineOption> &options)
{
    for (const auto &option : options) {
        if (parser.isSet(option)) {
            return true;
        }
    }
    return false;
}

Result parseLaunch(const QCommandLineParser &parser, const Options &options, LaunchOptions &launch)
{
    launch.profile = parser.value(options.profile);
    launch.main = launch.profile == QStringLiteral("main");
    launch.run = parser.value(options.run);
    launch.dryRun = parser.isSet(options.dryRun);
    launch.confirmQuit = parser.isSet(options.confirmQuit);
    bool number = false;
    const int seconds = parser.value(options.quitTimeout).toInt(&number);
    if (!number || seconds < 1 || seconds > 120) {
        return usageError(QStringLiteral("--quit-timeout must be between 1 and 120 seconds."));
    }
    launch.timeouts.quitMs = seconds * 1000;

    if (launch.main) {
        if (anySet(parser, {options.run, options.variant, options.confirmDisposable,
                            options.confirmValidatedSwitch})) {
            return usageError(QStringLiteral("Main profile accepts only the standard launch."));
        }
        if (!launch.dryRun && !parser.isSet(options.confirmMain)) {
            return {Outcome::Blocked,
                    QStringLiteral("Main profile requires explicit owner consent.")};
        }
        return {Outcome::Ok, {}};
    }

    const auto variant = parseVariant(parser.value(options.variant));
    if (!variant || !isUuid(launch.run) || !isUuid(launch.profile) ||
        parser.isSet(options.confirmMain)) {
        return usageError(
            QStringLiteral("Test launch requires valid --run, --profile and variant."));
    }
    if (parser.isSet(options.confirmValidatedSwitch)) {
        launch.validatedSwitchBuild = parser.value(options.confirmValidatedSwitch);
        if (launch.validatedSwitchBuild.isEmpty() || parser.isSet(options.confirmDisposable) ||
            *variant != LaunchVariant::HomeGuiAndChromium) {
            return usageError(
                QStringLiteral("Validated switch requires a build and the full variant."));
        }
    } else if (!launch.dryRun && !parser.isSet(options.confirmDisposable)) {
        return {Outcome::Blocked,
                QStringLiteral(
                    "Test launch requires named disposable-account or validated-switch consent.")};
    }
    launch.variant = *variant;
    return {Outcome::Ok, {}};
}

void printApp(QTextStream &out, const AppBundle &app, const QString &home)
{
    out << "Bundle com.openai.codex " << app.version << " (build " << app.build << ")\n"
        << diagnosticPath(app.path, home) << "/Contents/MacOS/"
        << QFileInfo(app.executable).fileName() << "\n";
}

void printStatus(QTextStream &out, const ProcessSnapshot &snapshot)
{
    if (snapshot.gui) {
        out << "Selected GUI PID " << snapshot.gui->pid << ", " << snapshot.companions.size()
            << " observed descendants.\n";
    } else {
        out << "No verified selected GUI observed.\n";
    }
    for (const auto &blocker : snapshot.blockers) {
        out << blocker << "\n";
    }
}

void printPlan(QTextStream &out, const LaunchPlan &plan, const QString &home)
{
    out << "Backend NSWorkspace / LaunchServices, without forced new instance.\n";
    if (plan.environment.isEmpty() && plan.arguments.isEmpty()) {
        out << "Standard launch with no overrides.\n";
    }
    for (auto it = plan.environment.cbegin(); it != plan.environment.cend(); ++it) {
        out << it.key() << "=" << diagnosticPath(it.value(), home) << "\n";
    }
    for (const auto &argument : plan.arguments) {
        const auto equals = argument.indexOf(u'=');
        out << argument.left(equals + 1) << diagnosticPath(argument.mid(equals + 1), home) << "\n";
    }
    out.flush();
}

Result validateTarget(const LaunchOptions &options, const QString &home, ProfilePaths &paths)
{
    if (options.main) {
        return {Outcome::Ok, {}};
    }
    return resolveProfile(home, options.run, options.profile, paths);
}

Result validateLaunch(const LaunchOptions &options, const QString &home, const AppBundle &app)
{
    const auto environment = checkLaunchEnvironment(conflictingEnvironmentKeys());
    if (environment.outcome != Outcome::Ok) {
        return environment;
    }
    if (!options.main && options.validatedSwitchBuild.isEmpty()) {
        const auto account = checkDisposableAccount(home);
        if (account.outcome != Outcome::Ok) {
            return account;
        }
    }

    if (!options.validatedSwitchBuild.isEmpty() && options.validatedSwitchBuild != app.build) {
        return {Outcome::Blocked,
                QStringLiteral("Installed build differs from the validated build.")};
    }

    AppBundle verified;
    const auto discovery = discoverApp(app.path, home, verified);
    if (discovery.outcome != Outcome::Ok) {
        return discovery;
    }
    if (verified.executable != app.executable || verified.version != app.version ||
        verified.build != app.build) {
        return {Outcome::Blocked, QStringLiteral("Bundle changed. Run inspect again.")};
    }
    ProfilePaths paths;
    return validateTarget(options, home, paths);
}

Result launch(const LaunchOptions &options, const AppBundle &app, const QString &home,
              QTextStream &out)
{
    ProfilePaths paths;
    const auto target = validateTarget(options, home, paths);
    if (target.outcome != Outcome::Ok) {
        return target;
    }
    const auto plan = makeLaunchPlan(options.variant, paths);
    printPlan(out, plan, home);
    if (options.dryRun) {
        return {Outcome::Ok, QStringLiteral("Dry run. Launch and Quit were skipped.")};
    }

    FileDescriptor lease;
    const auto lock = acquireTransition(home, lease);
    if (lock.outcome != Outcome::Ok) {
        return lock;
    }
    if (options.confirmQuit) {
        out << "Quit may interrupt pending work. Consent applies only to the verified Codex GUI.\n";
        out.flush();
    }

    const LaunchOperations operations{[&] {
                                          return inspectProcesses(app);
                                      },
                                      [&](const ProcessIdentity &process) {
                                          return requestGuiQuit(app, process);
                                      },
                                      processExited,
                                      [&] {
                                          return validateLaunch(options, home, app);
                                      },
                                      [&](int timeoutMs) {
                                          return openWithWorkspace(app.path, plan, timeoutMs);
                                      }};
    return runLaunch(operations, options.confirmQuit, options.timeouts);
}

Result runCommand(const QCommandLineParser &parser, const Options &options, QTextStream &out)
{
    const auto arguments = parser.positionalArguments();
    if (arguments.size() != 1) {
        return usageError(QStringLiteral("Specify one command. See --help."));
    }
    const auto command = arguments.constFirst();
    const auto home = systemHome();
    if (command != QStringLiteral("launch") && anySet(parser, launchOptions(options))) {
        return usageError(QStringLiteral("Launch options require the launch command."));
    }
    if (command == QStringLiteral("prepare")) {
        if (parser.isSet(options.app)) {
            return usageError(QStringLiteral("prepare does not take --app."));
        }
        PreparedRun run;
        const auto result = prepareRun(home, run);
        if (result.outcome == Outcome::Ok) {
            out << "Run " << run.id << "\nA " << run.profiles[0] << "\nB " << run.profiles[1]
                << "\n";
        }
        return result;
    }

    LaunchOptions launchParameters;
    if (command == QStringLiteral("launch")) {
        const auto parsed = parseLaunch(parser, options, launchParameters);
        if (parsed.outcome != Outcome::Ok) {
            return parsed;
        }
    } else if (command != QStringLiteral("inspect") && command != QStringLiteral("status")) {
        return usageError(QStringLiteral("Unknown command. See --help."));
    }

    if (parser.isSet(options.app) && parser.value(options.app).isEmpty()) {
        return usageError(QStringLiteral("--app requires a bundle path."));
    }
    AppBundle app;
    const auto result = discoverApp(parser.value(options.app), home, app);
    if (result.outcome != Outcome::Ok) {
        return result;
    }
    printApp(out, app, home);
    if (command == QStringLiteral("status")) {
        const auto snapshot = inspectProcesses(app);
        printStatus(out, snapshot);
        if (snapshot.gui || !snapshot.blockers.isEmpty()) {
            return {Outcome::Blocked, QStringLiteral("Transition is currently blocked.")};
        }
        return {Outcome::Ok, QStringLiteral("No known conflicting processes observed.")};
    }
    if (command == QStringLiteral("launch")) {
        return launch(launchParameters, app, home, out);
    }
    return {Outcome::Ok, QStringLiteral("Strict OpenAI signature validation passed.")};
}

} // namespace
} // namespace probe

int main(int argc, char *argv[])
{
    const QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("codex-launch-probe"));
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("Codex Desktop launch research on macOS."));
    const auto help = parser.addHelpOption();
    parser.addPositionalArgument(QStringLiteral("command"),
                                 QStringLiteral("inspect, prepare, status or launch"));
    const probe::Options options;
    parser.addOption(options.app);
    parser.addOptions(probe::launchOptions(options));
    QTextStream out(stdout);
    if (!parser.parse(app.arguments())) {
        out << "Invalid arguments. See --help.\n";
        return static_cast<int>(probe::Outcome::UsageError);
    }
    if (parser.isSet(help)) {
        out << parser.helpText();
        return 0;
    }
    const auto result = probe::runCommand(parser, options, out);
    if (!result.message.isEmpty()) {
        out << result.message << "\n";
    }
    return static_cast<int>(result.outcome);
}
