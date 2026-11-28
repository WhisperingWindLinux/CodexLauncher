#include "TestSupport.h"

#include <QTest>

class RecoveryTests : public QObject
{
    Q_OBJECT

private slots:
    void initialSaveFailure();
    void creationSaveFailure();
    void createdButNotActivated();
    void switchFailure_data();
    void switchFailure();
    void pendingStates_data();
    void pendingStates();
    void recoverySaveFailure();
    void recoverySymlink();
    void collisionAfterPreflight();
};

void RecoveryTests::initialSaveFailure()
{
    TestHome home;
    StorageOperations operations;
    operations.save = [](const QString &, const QByteArray &) {
        throw ProfileError("Synthetic disk full");
    };
    ProfileManager failing(home.temporary.path(), operations);
    QVERIFY_THROWS_EXCEPTION(ProfileError, failing.load());
    QVERIFY(!QFile::exists(home.storage.registryPath()));
    QCOMPARE(
        QDir(home.storage.profilesPath()).entryList(QDir::NoDotAndDotDot | QDir::AllEntries).size(),
        0);
    QCOMPARE(readFile(home.storage.activePath() + "/auth.json"), "synthetic-original-auth");
    QCOMPARE(home.manager.load().profiles.size(), 1);
}

void RecoveryTests::creationSaveFailure()
{
    TestHome home;
    const auto original = home.manager.load().activeProfileId;
    StorageOperations operations;
    operations.save = [](const QString &, const QByteArray &) {
        throw ProfileError("Synthetic save failure");
    };
    ProfileManager failing(home.temporary.path(), operations);
    QVERIFY_THROWS_EXCEPTION(ProfileError, failing.createProfile("Other"));
    const auto registry = home.manager.load();
    QCOMPARE(registry.activeProfileId, original);
    QCOMPARE(registry.profiles.size(), 1);
    QCOMPARE(readFile(home.storage.activePath() + "/auth.json"), "synthetic-original-auth");
    QCOMPARE(QDir(home.storage.profilesPath()).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size(),
             2);
}

void RecoveryTests::createdButNotActivated()
{
    TestHome home;
    const auto original = home.manager.load().activeProfileId;
    StorageOperations operations;
    operations.move = [](const QString &, const QString &) {
        throw ProfileError("Synthetic move failure");
    };
    ProfileManager failing(home.temporary.path(), operations);
    try {
        failing.createProfile("Other");
        QFAIL("Creation must report the activation failure");
    } catch (const ProfileError &error) {
        QVERIFY(QString::fromUtf8(error.what()).contains("Profile created, but not activated"));
    }
    const auto registry = home.manager.load();
    QCOMPARE(registry.activeProfileId, original);
    QCOMPARE(registry.profiles.size(), 2);
    QVERIFY(!registry.pendingSwitch);
    const auto other = registry.profiles[1].id;
    QVERIFY(QFile::exists(home.storage.savedPath(other) + "/nested/history"));
    QVERIFY(!QFile::exists(home.storage.savedPath(other) + "/auth.json"));
    home.manager.switchProfile(other);
    QCOMPARE(home.manager.load().activeProfileId, other);
}

void RecoveryTests::switchFailure_data()
{
    QTest::addColumn<QList<int>>("moveFailures");
    QTest::addColumn<QList<int>>("saveFailures");
    QTest::addColumn<bool>("pending");
    QTest::addColumn<bool>("completeTarget");
    QTest::newRow("pending-save") << QList<int>{} << QList<int>{1} << false << false;
    QTest::newRow("first-rename") << QList<int>{1} << QList<int>{} << false << false;
    QTest::newRow("second-rename") << QList<int>{2} << QList<int>{} << false << false;
    QTest::newRow("final-save") << QList<int>{} << QList<int>{2} << false << false;
    QTest::newRow("rollback-move") << QList<int>{2, 3} << QList<int>{} << true << false;
    QTest::newRow("rollback-first-reverse") << QList<int>{3} << QList<int>{2} << true << true;
    QTest::newRow("rollback-second-reverse") << QList<int>{4} << QList<int>{2} << true << false;
    QTest::newRow("marker-clear") << QList<int>{1} << QList<int>{2} << true << false;
}

void RecoveryTests::switchFailure()
{
    QFETCH(QList<int>, moveFailures);
    QFETCH(QList<int>, saveFailures);
    QFETCH(bool, pending);
    QFETCH(bool, completeTarget);
    TestHome home;
    const auto target = home.manager.load().activeProfileId;
    const auto from = home.addProfile();
    writeFile(home.storage.activePath() + "/auth.json", "synthetic-work-auth");
    int moves = 0;
    int saves = 0;
    StorageOperations operations;
    operations.move = [&](const QString &source, const QString &destination) {
        if (moveFailures.contains(++moves)) {
            throw ProfileError("Synthetic rename failure");
        }
        ProfileFiles::moveExclusive(source, destination);
    };
    operations.save = [&](const QString &path, const QByteArray &data) {
        if (saveFailures.contains(++saves)) {
            throw ProfileError("Synthetic registry failure");
        }
        ProfileFiles::atomicWrite(path, data);
    };
    ProfileManager failing(home.temporary.path(), operations);
    QVERIFY_THROWS_EXCEPTION(ProfileError, failing.switchProfile(target));
    auto registry = home.manager.load();
    QCOMPARE(registry.pendingSwitch.has_value(), pending);
    QCOMPARE(registry.activeProfileId, from);
    if (pending) {
        QVERIFY_THROWS_EXCEPTION(ProfileError, home.manager.createProfile("Blocked"));
        QVERIFY_THROWS_EXCEPTION(ProfileError, home.manager.renameProfile(from, "Blocked"));
        QVERIFY_THROWS_EXCEPTION(ProfileError, home.manager.switchProfile(target));
        home.manager.recover();
        registry = home.manager.load();
    }
    QVERIFY(!registry.pendingSwitch);
    const auto active = completeTarget ? target : from;
    const auto saved = completeTarget ? from : target;
    QCOMPARE(registry.activeProfileId, active);
    QCOMPARE(readFile(home.storage.activePath() + "/auth.json"),
             completeTarget ? QByteArray("synthetic-original-auth")
                            : QByteArray("synthetic-work-auth"));
    QCOMPARE(readFile(home.storage.savedPath(saved) + "/auth.json"),
             completeTarget ? QByteArray("synthetic-work-auth")
                            : QByteArray("synthetic-original-auth"));
    QVERIFY(!QFile::exists(home.storage.savedPath(active)));
}

void RecoveryTests::pendingStates_data()
{
    QTest::addColumn<int>("pattern");
    QTest::newRow("not-started-101") << 5;
    QTest::newRow("first-rename-011") << 3;
    QTest::newRow("both-renames-110") << 6;
    QTest::newRow("unknown-111") << 7;
    QTest::newRow("unknown-000") << 0;
    QTest::newRow("unknown-001") << 1;
    QTest::newRow("unknown-010") << 2;
    QTest::newRow("unknown-100") << 4;
}

void RecoveryTests::pendingStates()
{
    QFETCH(int, pattern);
    TestHome home;
    const auto to = home.manager.load().activeProfileId;
    const auto from = home.addProfile();
    auto registry = home.manager.load();
    registry.pendingSwitch = {from, to};
    home.storage.saveRegistry(registry);
    // Start with 101. Hide fixtures rather than deleting any data to synthesize all eight patterns.
    if (!(pattern & 4)) {
        home.storage.moveDirectory(home.storage.activePath(),
                                   home.temporary.path() + "/hidden-active");
    }
    if (pattern & 2) {
        QVERIFY(QDir().mkdir(home.storage.savedPath(from)));
        writeFile(home.storage.savedPath(from) + "/marker", "from");
    }
    if (!(pattern & 1)) {
        home.storage.moveDirectory(home.storage.savedPath(to),
                                   home.temporary.path() + "/hidden-to");
    }
    ProfileManager restarted(home.temporary.path());
    QVERIFY(restarted.load().pendingSwitch);
    const auto before = readFile(home.storage.registryPath());
    if (pattern == 5 || pattern == 3 || pattern == 6) {
        restarted.recover();
        registry = restarted.load();
        QVERIFY(!registry.pendingSwitch);
        QCOMPARE(registry.activeProfileId, pattern == 6 ? to : from);
        QVERIFY(QFile::exists(home.storage.activePath()));
    } else {
        QVERIFY_THROWS_EXCEPTION(ProfileError, restarted.recover());
        QCOMPARE(readFile(home.storage.registryPath()), before);
        QCOMPARE(home.storage.directoryPresent(home.storage.activePath()), bool(pattern & 4));
        QCOMPARE(home.storage.directoryPresent(home.storage.savedPath(from)), bool(pattern & 2));
        QCOMPARE(home.storage.directoryPresent(home.storage.savedPath(to)), bool(pattern & 1));
    }
}

void RecoveryTests::recoverySaveFailure()
{
    TestHome home;
    const auto to = home.manager.load().activeProfileId;
    const auto from = home.addProfile();
    auto registry = home.manager.load();
    registry.pendingSwitch = {from, to};
    home.storage.saveRegistry(registry);
    home.storage.moveDirectory(home.storage.activePath(), home.storage.savedPath(from));
    StorageOperations operations;
    operations.save = [](const QString &, const QByteArray &) {
        throw ProfileError("Synthetic recovery save failure");
    };
    ProfileManager failing(home.temporary.path(), operations);
    QVERIFY_THROWS_EXCEPTION(ProfileError, failing.recover());
    QVERIFY(home.manager.load().pendingSwitch);
    QVERIFY(QFile::exists(home.storage.activePath()));
    QVERIFY(!QFile::exists(home.storage.savedPath(from)));
    home.manager.recover();
    QVERIFY(!home.manager.load().pendingSwitch);
    QCOMPARE(home.manager.load().activeProfileId, from);
}

void RecoveryTests::recoverySymlink()
{
    TestHome home;
    const auto to = home.manager.load().activeProfileId;
    const auto from = home.addProfile();
    auto registry = home.manager.load();
    registry.pendingSwitch = {from, to};
    home.storage.saveRegistry(registry);
    const auto path = home.storage.savedPath(from);
    QVERIFY(symlink("/nonexistent-fixture", QFile::encodeName(path).constData()) == 0);
    const auto before = readFile(home.storage.registryPath());
    QVERIFY_THROWS_EXCEPTION(ProfileError, home.manager.recover());
    QCOMPARE(readFile(home.storage.registryPath()), before);
    QVERIFY(QFileInfo(path).isSymbolicLink());
}

void RecoveryTests::collisionAfterPreflight()
{
    TestHome home;
    const auto to = home.manager.load().activeProfileId;
    const auto from = home.addProfile();
    StorageOperations operations;
    operations.move = [&](const QString &source, const QString &destination) {
        // Arrives after ProfileStorage's vacancy check: the kernel must still refuse replacement.
        if (destination == home.storage.savedPath(from)) {
            QVERIFY(QDir().mkdir(destination));
            writeFile(destination + "/collision", "preserve");
        }
        ProfileFiles::moveExclusive(source, destination);
    };
    ProfileManager failing(home.temporary.path(), operations);
    QVERIFY_THROWS_EXCEPTION(ProfileError, failing.switchProfile(to));
    QCOMPARE(readFile(home.storage.savedPath(from) + "/collision"), "preserve");
    QCOMPARE(decodeRegistry(readFile(home.storage.registryPath())).activeProfileId, from);
    QVERIFY(QFile::exists(home.storage.savedPath(to) + "/auth.json"));
    QVERIFY(QFile::exists(home.storage.activePath() + "/nested/history"));
    QVERIFY_THROWS_EXCEPTION(ProfileError, home.manager.load());
}

QTEST_GUILESS_MAIN(RecoveryTests)
#include "RecoveryTests.moc"
