#include "MacLaunch.h"
#include "ProfilePaths.h"

#import <AppKit/AppKit.h>
#include <QCoreApplication>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSaveFile>
#include <QTextStream>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <unistd.h>

namespace {

int holdLock(const QString &home)
{
    probe::FileDescriptor lease;
    if (probe::acquireTransition(home, lease).outcome != probe::Outcome::Ok) {
        return 3;
    }

    QTextStream out(stdout);
    out << "locked\n";
    out.flush();
    std::getchar();
    // Simulate abrupt exit without unwinding the lease object.
    _exit(0);
}

int requestDetached(const QString &bundle, const probe::LaunchPlan &plan)
{
    QProcess process;
    process.setProgram(bundle + QStringLiteral("/Contents/MacOS/probe_fixture"));
    process.setArguments(plan.arguments);
    QProcessEnvironment environment;
    for (auto it = plan.environment.cbegin(); it != plan.environment.cend(); ++it) {
        environment.insert(it.key(), it.value());
    }
    process.setProcessEnvironment(environment);
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    return process.startDetached() ? 0 : 4;
}

int requestOpenTool(const QString &bundle, const probe::LaunchPlan &plan)
{
    QStringList arguments;
    for (auto it = plan.environment.cbegin(); it != plan.environment.cend(); ++it) {
        arguments << QStringLiteral("--env") << (it.key() + u'=' + it.value());
    }
    arguments << bundle << QStringLiteral("--args") << plan.arguments;
    QProcess process;
    process.setStandardOutputFile(QProcess::nullDevice());
    process.setStandardErrorFile(QProcess::nullDevice());
    process.start(QStringLiteral("/usr/bin/open"), arguments);
    return process.waitForFinished(5000) && process.exitStatus() == QProcess::NormalExit &&
                   process.exitCode() == 0
               ? 0
               : 4;
}

int requestTransportLaunch(const QStringList &arguments)
{
    const probe::LaunchPlan plan{
        {arguments.at(4)},
        {{QStringLiteral("PROBE_FIXTURE_OUTPUT"), arguments.at(3)},
         {QStringLiteral("PROBE_FIXTURE_PATH"), arguments.at(5)},
         {QStringLiteral("PROBE_FIXTURE_DRIVER_PID"), QString::number(getpid())}}};
    const auto &transport = arguments.at(1);
    const auto &bundle = arguments.at(2);
    if (transport == QStringLiteral("detached")) {
        return requestDetached(bundle, plan);
    }
    if (transport == QStringLiteral("open-tool")) {
        return requestOpenTool(bundle, plan);
    }
    if (transport != QStringLiteral("workspace")) {
        return 2;
    }

    const auto opened = probe::openWithWorkspace(bundle, plan, 5000);
    QTextStream out(stdout);
    out << opened.result.message << "\n";
    return static_cast<int>(opened.result.outcome);
}

int writeWorkspaceEvidence(const QStringList &arguments)
{
    const QString output = qEnvironmentVariable("PROBE_FIXTURE_OUTPUT");
    if (output.isEmpty()) {
        return 2;
    }

    QJsonArray matchingArguments;
    for (const auto &argument : arguments) {
        if (argument.startsWith(QStringLiteral("--user-data-dir="))) {
            matchingArguments.append(argument);
        }
    }
    const QJsonObject evidence{
        {QStringLiteral("arguments"), matchingArguments},
        {QStringLiteral("pid"), static_cast<int>(getpid())},
        {QStringLiteral("environment"), qEnvironmentVariable("PROBE_FIXTURE_PATH")}};
    QSaveFile file(output);
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(evidence).toJson()) < 0 ||
        !file.commit()) {
        return 4;
    }
    return 0;
}

void publishAfterDriverExit(QStringList arguments, int driverPid, int attempts)
{
    if (kill(driverPid, 0) == -1 && errno == ESRCH) {
        std::exit(writeWorkspaceEvidence(arguments));
    }
    if (attempts == 0) {
        std::exit(4);
    }
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 50 * NSEC_PER_MSEC), dispatch_get_main_queue(),
                   ^{
                     publishAfterDriverExit(arguments, driverPid, attempts - 1);
                   });
}

int runWorkspaceFixture(const QStringList &arguments)
{
    const int driverPid = qEnvironmentVariableIntValue("PROBE_FIXTURE_DRIVER_PID");
    if (driverPid <= 0) {
        return 2;
    }
    // AppKit must register a launched test application to exercise the real
    // LaunchServices callback. LSUIElement gives it no Dock icon or windows.
    @autoreleasepool {
        [NSApplication sharedApplication];
        publishAfterDriverExit(arguments, driverPid, 100);
        [NSApp run];
    }
    return 0;
}

} // namespace

int main(int argc, char *argv[])
{
    const QCoreApplication app(argc, argv);
    const auto arguments = app.arguments();
    if (arguments.size() == 3 && arguments.at(1) == QStringLiteral("hold-lock")) {
        return holdLock(arguments.at(2));
    }
    if (arguments.size() == 6) {
        return requestTransportLaunch(arguments);
    }
    return runWorkspaceFixture(arguments);
}
