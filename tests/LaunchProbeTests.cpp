#include "LaunchProbe.h"

#include <QtTest>
#include <climits>

using namespace Qt::StringLiterals;

namespace {

const probe::ProcessIdentity oldGui{101, 1};
const probe::ProcessIdentity backendDaemon{102, 2};

struct Scenario
{
    QList<probe::ProcessSnapshot> states{{}};
    probe::Result preflight{probe::Outcome::Ok, {}};
    probe::OpenResult opened{{probe::Outcome::Ok, {}}, 202};
    bool quitAccepted = true;
    bool exited = true;
    int inspections = 0;
    int quits = 0;
    int opens = 0;

    probe::LaunchOperations operations()
    {
        return {[&] {
                    return states.at(qMin<qsizetype>(inspections++, states.size() - 1));
                },
                [&](const probe::ProcessIdentity &process) {
                    ++quits;
                    return process == oldGui && quitAccepted;
                },
                [&](const probe::ProcessIdentity &) {
                    return exited;
                },
                [&] {
                    return preflight;
                },
                [&](int) {
                    ++opens;
                    return opened;
                }};
    }
};

const probe::Timeouts quick{12, 50, 16, 3, 1};

} // namespace

class LaunchProbeTests : public QObject
{
    Q_OBJECT

private slots:
    void conflictingProcessesBlock();
    void rechecksBeforeLaunch();
    void gracefulQuitAndLaunch();
    void quitDenialAndTimeout();
    void rejectsUnexpectedStartup_data();
    void rejectsUnexpectedStartup();
};

void LaunchProbeTests::conflictingProcessesBlock()
{
    Scenario scenario;
    scenario.states = {{oldGui, {u"external writer"_s}, {backendDaemon}}};
    QCOMPARE(probe::runLaunch(scenario.operations(), true, quick).outcome, probe::Outcome::Blocked);
    QCOMPARE(scenario.quits, 0);
    QCOMPARE(scenario.opens, 0);

    scenario.states = {{oldGui, {}, {}}};
    QCOMPARE(probe::runLaunch(scenario.operations(), false, quick).outcome,
             probe::Outcome::Blocked);
    QCOMPARE(scenario.quits, 0);
    QCOMPARE(scenario.opens, 0);
}

void LaunchProbeTests::rechecksBeforeLaunch()
{
    Scenario scenario;
    scenario.states = {{}, {oldGui, {}, {}}};
    QCOMPARE(probe::runLaunch(scenario.operations(), true, quick).outcome, probe::Outcome::Blocked);
    QCOMPARE(scenario.quits, 0);
    QCOMPARE(scenario.opens, 0);
}

void LaunchProbeTests::gracefulQuitAndLaunch()
{
    Scenario scenario;
    scenario.states = {
        {oldGui, {}, {backendDaemon}}, {}, {}, {{probe::ProcessIdentity{202, LLONG_MAX}}, {}, {}}};
    QCOMPARE(probe::runLaunch(scenario.operations(), true, quick).outcome,
             probe::Outcome::ProcessStartedProfileUnverified);
    QCOMPARE(scenario.quits, 1);
    QCOMPARE(scenario.opens, 1);
}

void LaunchProbeTests::quitDenialAndTimeout()
{
    Scenario rejected;
    rejected.states = {{oldGui, {}, {}}};
    rejected.quitAccepted = false;
    QCOMPARE(probe::runLaunch(rejected.operations(), true, quick).outcome, probe::Outcome::Blocked);
    QCOMPARE(rejected.quits, 1);
    QCOMPARE(rejected.opens, 0);

    Scenario stuck;
    stuck.states = {{oldGui, {}, {backendDaemon}}, {}};
    stuck.exited = false;
    QCOMPARE(probe::runLaunch(stuck.operations(), true, quick).outcome, probe::Outcome::Blocked);
    QCOMPARE(stuck.quits, 1);
    QCOMPARE(stuck.opens, 0);
}

void LaunchProbeTests::rejectsUnexpectedStartup_data()
{
    QTest::addColumn<int>("example");
    QTest::addColumn<probe::Outcome>("result");
    QTest::newRow("launch-error") << 0 << probe::Outcome::Failed;
    QTest::newRow("launch-timeout") << 1 << probe::Outcome::Unknown;
    QTest::newRow("gui-reused") << 2 << probe::Outcome::Unknown;
    QTest::newRow("different-gui") << 3 << probe::Outcome::Unknown;
    QTest::newRow("gui-exits") << 4 << probe::Outcome::Failed;
    QTest::newRow("gui-never-appears") << 5 << probe::Outcome::Unknown;
    QTest::newRow("launch-error-and-process-appears") << 6 << probe::Outcome::Unknown;
}

void LaunchProbeTests::rejectsUnexpectedStartup()
{
    QFETCH(int, example);
    QFETCH(probe::Outcome, result);
    const probe::ProcessIdentity expected{202, LLONG_MAX};
    Scenario scenario;
    scenario.states = {{}, {}};
    switch (example) {
    case 0:
        scenario.opened.result.outcome = probe::Outcome::Failed;
        break;
    case 1:
        scenario.opened.result.outcome = probe::Outcome::Unknown;
        break;
    case 2:
        scenario.states.append(probe::ProcessSnapshot{{probe::ProcessIdentity{202, 1}}, {}, {}});
        break;
    case 3:
        scenario.states.append(
            probe::ProcessSnapshot{{probe::ProcessIdentity{999, LLONG_MAX}}, {}, {}});
        break;
    case 4:
        scenario.states.append(probe::ProcessSnapshot{{expected}, {}, {}});
        scenario.states.append(probe::ProcessSnapshot{});
        break;
    case 6:
        scenario.opened.result.outcome = probe::Outcome::Failed;
        scenario.states.append(probe::ProcessSnapshot{{expected}, {}, {}});
        break;
    default:
        break;
    }
    QCOMPARE(probe::runLaunch(scenario.operations(), false, quick).outcome, result);
    QCOMPARE(scenario.quits, 0);
    QCOMPARE(scenario.opens, 1);
}

QTEST_GUILESS_MAIN(LaunchProbeTests)
#include "LaunchProbeTests.moc"
