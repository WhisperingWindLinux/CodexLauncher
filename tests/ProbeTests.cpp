#include "AppDiscovery.h"
#include "LaunchPolicy.h"
#include "MacEnvironment.h"
#include "ProfilePaths.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QUuid>
#include <QtTest>
#include <cerrno>
#include <csignal>
#include <sys/stat.h>
#include <unistd.h>

using namespace Qt::StringLiterals;

namespace {

QString fixtureBundle()
{
    return QCoreApplication::applicationDirPath() + u"/probe_fixture.app"_s;
}

QString fixtureExecutable()
{
    return fixtureBundle() + u"/Contents/MacOS/probe_fixture"_s;
}

mode_t modeOf(const QString &path)
{
    struct stat metadata = {};

    if (lstat(QFile::encodeName(path).constData(), &metadata) != 0) {
        return 0;
    }
    return metadata.st_mode & ALLPERMS;
}

bool makeFile(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::NewOnly);
}

} // namespace

class ProbeTests : public QObject
{
    Q_OBJECT

private slots:
    void privateProfiles();
    void rejectAliasesAndMissingEntries();
    void rejectExistingDefaultStorage();
    void lockIsProcessScoped();
    void exactLaunchPlans();
    void rejectsEnvironmentWithoutDisclosingValue();
    void absentLaunchdKeyIsNotAConflict();
    void rejectsUntrustedBundle();
    void fixtureReceivesArgumentsAndEnvironment_data();
    void fixtureReceivesArgumentsAndEnvironment();
};

void ProbeTests::privateProfiles()
{
    QTemporaryDir folder(u"/private/tmp/codex probe Ж-XXXXXX"_s);
    QVERIFY(folder.isValid());
    const QString home = QFileInfo(folder.path()).canonicalFilePath();
    QVERIFY(QDir(home).mkdir(u".codex"_s));
    const QString sentinel = home + u"/.codex/synthetic-sentinel"_s;
    QVERIFY(makeFile(sentinel));

    probe::PreparedRun run;
    QCOMPARE(probe::prepareRun(home, run).outcome, probe::Outcome::Ok);
    QVERIFY(probe::isUuid(run.id));
    QVERIFY(run.profiles[0] != run.profiles[1]);

    probe::ProfilePaths a;
    probe::ProfilePaths b;
    QCOMPARE(probe::resolveProfile(home, run.id, run.profiles[0], a).outcome, probe::Outcome::Ok);
    QCOMPARE(probe::resolveProfile(home, run.id, run.profiles[1], b).outcome, probe::Outcome::Ok);
    const auto root = home + u"/.codex-launcher/probe/"_s + run.id;
    for (const auto &path : {a.codexHome, a.electronData, b.codexHome, b.electronData}) {
        QCOMPARE(modeOf(path), mode_t(0700));
        QCOMPARE(modeOf(QFileInfo(path).absolutePath()), mode_t(0700));
        QVERIFY(path.startsWith(root + u'/'));
        QVERIFY(QDir(path).isEmpty());
    }
    QCOMPARE(modeOf(root), mode_t(0700));
    QCOMPARE(modeOf(QFileInfo(root).absolutePath()), mode_t(0700));
    QCOMPARE(modeOf(home + u"/.codex-launcher"_s), mode_t(0700));
    QVERIFY(makeFile(a.codexHome + u"/synthetic-A"_s));
    QVERIFY(QDir(b.codexHome).isEmpty());
    QVERIFY(QFileInfo::exists(sentinel));

    probe::PreparedRun another;
    QCOMPARE(probe::prepareRun(home, another).outcome, probe::Outcome::Ok);
    QVERIFY(another.id != run.id);
    QVERIFY(QFileInfo::exists(a.codexHome + u"/synthetic-A"_s));
}

void ProbeTests::rejectAliasesAndMissingEntries()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const auto home = QFileInfo(folder.path()).canonicalFilePath();
    probe::PreparedRun run;
    QCOMPARE(probe::prepareRun(home, run).outcome, probe::Outcome::Ok);
    probe::ProfilePaths a;
    probe::ProfilePaths b;
    QCOMPARE(probe::resolveProfile(home, run.id, run.profiles[0], a).outcome, probe::Outcome::Ok);
    QCOMPARE(probe::resolveProfile(home, run.id, run.profiles[1], b).outcome, probe::Outcome::Ok);
    probe::ProfilePaths unused;
    QCOMPARE(probe::resolveProfile(home, u".."_s, run.profiles[0], unused).outcome,
             probe::Outcome::UsageError);

    const auto outside = QFile::encodeName(home + u"/synthetic-outside"_s);
    QVERIFY(makeFile(QFile::decodeName(outside)));
    const auto linked = QFile::encodeName(a.electronData + u"/link"_s);
    QCOMPARE(symlink(outside.constData(), linked.constData()), 0);
    QCOMPARE(probe::resolveProfile(home, run.id, run.profiles[0], unused).outcome,
             probe::Outcome::Blocked);
    QCOMPARE(unlink(linked.constData()), 0);
    QCOMPARE(link(outside.constData(), linked.constData()), 0);
    QCOMPARE(probe::resolveProfile(home, run.id, run.profiles[0], unused).outcome,
             probe::Outcome::Blocked);

    QVERIFY(QDir().rmdir(b.electronData));
    QCOMPARE(probe::resolveProfile(home, run.id, run.profiles[1], unused).outcome,
             probe::Outcome::Blocked);
    QCOMPARE(symlink(QFile::encodeName(a.electronData).constData(),
                     QFile::encodeName(b.electronData).constData()),
             0);
    QCOMPARE(probe::resolveProfile(home, run.id, run.profiles[1], unused).outcome,
             probe::Outcome::Blocked);
}

void ProbeTests::rejectExistingDefaultStorage()
{
    QTemporaryDir folder;
    const auto home = QFileInfo(folder.path()).canonicalFilePath();
    QCOMPARE(probe::checkDisposableAccount(home).outcome, probe::Outcome::Ok);
    QVERIFY(QDir(home).mkpath(u"Library/Application Support/Codex"_s));
    QCOMPARE(probe::checkDisposableAccount(home).outcome, probe::Outcome::Blocked);
}

void ProbeTests::lockIsProcessScoped()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const auto home = QFileInfo(folder.path()).canonicalFilePath();
    QProcess holder;
    holder.start(fixtureExecutable(), {u"hold-lock"_s, home});
    QVERIFY(holder.waitForReadyRead(3000));
    QCOMPARE(holder.readAllStandardOutput(), QByteArray("locked\n"));

    QProcess contender;
    contender.start(fixtureExecutable(), {u"hold-lock"_s, home});
    QVERIFY(contender.waitForFinished(3000));
    QCOMPARE(contender.exitCode(), 3);
    probe::FileDescriptor lease;
    QCOMPARE(probe::acquireTransition(home, lease).outcome, probe::Outcome::Blocked);

    holder.closeWriteChannel();
    QVERIFY(holder.waitForFinished(3000));
    QCOMPARE(probe::acquireTransition(home, lease).outcome, probe::Outcome::Ok);
    QCOMPARE(modeOf(home + u"/.codex-launcher/probe/transition.lock"_s), mode_t(0600));
}

void ProbeTests::exactLaunchPlans()
{
    const probe::ProfilePaths paths{u"/private/тест A/codex-home"_s,
                                    u"/private/тест A/electron-data"_s};
    const auto standard = probe::makeLaunchPlan(probe::LaunchVariant::Standard, paths);
    QVERIFY(standard.arguments.isEmpty());
    QVERIFY(standard.environment.isEmpty());

    const auto home = probe::makeLaunchPlan(probe::LaunchVariant::HomeOnly, paths);
    QCOMPARE(home.environment.keys(), QStringList{u"CODEX_HOME"_s});
    QVERIFY(home.arguments.isEmpty());

    const auto gui = probe::makeLaunchPlan(probe::LaunchVariant::HomeAndGui, paths);
    QCOMPARE(gui.environment.value(u"CODEX_HOME"_s), paths.codexHome);
    QCOMPARE(gui.environment.value(u"CODEX_ELECTRON_USER_DATA_PATH"_s), paths.electronData);
    QVERIFY(gui.arguments.isEmpty());

    const auto complete = probe::makeLaunchPlan(probe::LaunchVariant::HomeGuiAndChromium, paths);
    QCOMPARE(complete.environment, gui.environment);
    QCOMPARE(complete.arguments, QStringList{u"--user-data-dir="_s + paths.electronData});
}

void ProbeTests::rejectsEnvironmentWithoutDisclosingValue()
{
    const char *key = "CODEX_HOME";
    const auto previous = qgetenv(key);
    const auto restore = qScopeGuard([&] {
        if (previous.isNull()) {
            qunsetenv(key);
        } else {
            qputenv(key, previous);
        }
    });
    QVERIFY(qputenv(key, "fixture-override"));
    const auto result = probe::checkLaunchEnvironment({u"CODEX_HOME"_s});
    QCOMPARE(result.outcome, probe::Outcome::Blocked);
    QVERIFY(result.message.contains(u"CODEX_HOME"_s));
    QVERIFY(!result.message.contains(u"fixture-override"_s));
}

void ProbeTests::absentLaunchdKeyIsNotAConflict()
{
    const auto key = u"CODEX_LAUNCHER_SYNTHETIC_"_s + QUuid::createUuid().toString(QUuid::Id128);
    const auto result = probe::checkLaunchEnvironment({key});
    QVERIFY2(result.outcome == probe::Outcome::Ok, qPrintable(result.message));
}

void ProbeTests::rejectsUntrustedBundle()
{
    probe::AppBundle app;
    QCOMPARE(probe::discoverApp(fixtureBundle(), {}, app).outcome, probe::Outcome::Blocked);

    QTemporaryDir folder;
    const auto bundle = folder.path() + u"/Impostor.app"_s;
    QVERIFY(QDir().mkpath(bundle + u"/Contents/MacOS"_s));
    QFile plist(bundle + u"/Contents/Info.plist"_s);
    QVERIFY(plist.open(QIODevice::WriteOnly));
    QVERIFY(plist.write(R"(<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
<key>CFBundleIdentifier</key><string>com.openai.codex</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleExecutable</key><string>fixture</string>
<key>CFBundleShortVersionString</key><string>1.0</string>
<key>CFBundleVersion</key><string>1</string>
</dict></plist>)") > 0);
    plist.close();
    const auto executable = bundle + u"/Contents/MacOS/fixture"_s;
    QVERIFY(QFile::copy(fixtureExecutable(), executable));
    QVERIFY(QFile::setPermissions(executable, QFileDevice::ReadOwner | QFileDevice::ExeOwner));
    const auto result = probe::discoverApp(bundle, {}, app);
    QCOMPARE(result.outcome, probe::Outcome::Blocked);
    QVERIFY2(result.message.contains(u"signature"_s), qPrintable(result.message));
}

void ProbeTests::fixtureReceivesArgumentsAndEnvironment_data()
{
    QTest::addColumn<QString>("transport");
    QTest::newRow("NSWorkspace") << u"workspace"_s;
    QTest::newRow("QProcess") << u"detached"_s;
    QTest::newRow("open") << u"open-tool"_s;
}

void ProbeTests::fixtureReceivesArgumentsAndEnvironment()
{
    QFETCH(QString, transport);
    QTemporaryDir folder(u"/private/tmp/codex transport Ж-XXXXXX"_s);
    QVERIFY(folder.isValid());
    const auto output = folder.path() + u"/observed.json"_s;
    const auto profile = folder.path() + u"/profile с пробелами"_s;
    const auto argument = u"--user-data-dir="_s + profile;
    QProcess driver;
    driver.start(fixtureExecutable(), {transport, fixtureBundle(), output, argument, profile});
    QVERIFY(driver.waitForFinished(8000));
    QVERIFY2(driver.exitCode() == 0, driver.readAllStandardOutput().constData());
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(output), 4500);

    QFile evidence(output);
    QVERIFY(evidence.open(QIODevice::ReadOnly));
    const auto observed = QJsonDocument::fromJson(evidence.readAll()).object();
    QCOMPARE(observed.value(u"environment"_s).toString(), profile);
    QCOMPARE(observed.value(u"arguments"_s).toArray(), QJsonArray{argument});
    const int pid = observed.value(u"pid"_s).toInt();
    QVERIFY(pid > 0);
    QTRY_VERIFY_WITH_TIMEOUT(kill(pid, 0) == -1 && errno == ESRCH, 3000);
}

QTEST_GUILESS_MAIN(ProbeTests)
#include "ProbeTests.moc"
