#include "TestSupport.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QTest>
#include <QUuid>
#include <sys/socket.h>
#include <sys/un.h>

class ProfileTests : public QObject
{
    Q_OBJECT

private slots:
    void registerInPlace();
    void missingSource();
    void corruptRegistry();
    void unregisteredFirstRun();
    void createAndRoundTrip();
    void copyWithoutAuthorization();
    void names();
    void nativeRegistryWriteFailure();
    void malformedRegistry_data();
    void malformedRegistry();
    void symlinkRoots_data();
    void symlinkRoots();
    void copyLinksAndSpecialEntries();
    void authorizationRemovalFailure();
    void copyReadFailure();
    void destinationCollision();
    void savedProfileMissing();
    void orphanIgnored();
    void unexpectedContainerData();
};

void ProfileTests::registerInPlace()
{
    TestHome home;
    QVERIFY(chmod(QFile::encodeName(home.storage.activePath()).constData(), 0750) == 0);
    const auto before = readFile(home.storage.activePath() + "/auth.json");
    const auto state = home.manager.load();
    QCOMPARE(state.profiles.size(), 1);
    QCOMPARE(state.profiles[0].name, "Default");
    QCOMPARE(state.profiles[0].id, state.activeProfileId);
    QVERIFY(!QFile::exists(home.storage.savedPath(state.activeProfileId)));
    QCOMPARE(readFile(home.storage.activePath() + "/auth.json"), before);
    QCOMPARE(permissions(home.storage.activePath()), mode_t(0750));
    QCOMPARE(permissions(home.storage.rootPath()), mode_t(0700));
    QCOMPARE(permissions(home.storage.profilesPath()), mode_t(0700));
    QCOMPARE(permissions(home.storage.containerPath(state.activeProfileId)), mode_t(0700));
    QCOMPARE(permissions(home.storage.registryPath()), mode_t(0600));
    const auto json = readFile(home.storage.registryPath());
    QVERIFY(!json.contains("synthetic"));
    QVERIFY(!json.contains("pendingSwitch"));
    ProfileManager restarted(home.temporary.path());
    QCOMPARE(restarted.load().activeProfileId, state.activeProfileId);
}

void ProfileTests::missingSource()
{
    QTemporaryDir temporary;
    ProfileManager manager(temporary.path());
    QVERIFY_THROWS_EXCEPTION(ProfileError, manager.load());
    QVERIFY(!QFile::exists(temporary.path() + "/.codex"));
    QVERIFY(!QFile::exists(temporary.path() + "/.codex-profile-manager"));
}

void ProfileTests::corruptRegistry()
{
    TestHome home;
    home.manager.load();
    writeFile(home.storage.registryPath(), "{broken");
    QVERIFY_THROWS_EXCEPTION(ProfileError, home.manager.load());
    QVERIFY_THROWS_EXCEPTION(ProfileError, home.manager.createProfile("Other"));
    QCOMPARE(readFile(home.storage.registryPath()), "{broken");
    QCOMPARE(readFile(home.storage.activePath() + "/auth.json"), "synthetic-original-auth");
}

void ProfileTests::unregisteredFirstRun()
{
    TestHome home;
    QVERIFY(QDir().mkpath(home.storage.profilesPath() + "/unknown"));
    writeFile(home.storage.profilesPath() + "/unknown/data", "preserve");
    QVERIFY_THROWS_EXCEPTION(ProfileError, home.manager.load());
    QCOMPARE(readFile(home.storage.profilesPath() + "/unknown/data"), "preserve");
    QVERIFY(!QFile::exists(home.storage.registryPath()));
}

void ProfileTests::createAndRoundTrip()
{
    TestHome home;
    const auto original = home.manager.load().activeProfileId;
    QVERIFY(chmod(QFile::encodeName(home.storage.activePath() + "/.hidden").constData(), 0640) ==
            0);
    const auto work = home.addProfile();
    auto state = home.manager.load();
    QCOMPARE(state.profiles.size(), 2);
    QCOMPARE(state.activeProfileId, work);
    QVERIFY(!state.pendingSwitch);
    QVERIFY(!QFile::exists(home.storage.savedPath(work)));
    QVERIFY(!QFile::exists(home.storage.activePath() + "/auth.json"));
    QVERIFY(!QFile::exists(home.storage.activePath() + "/auth.json.bak"));
    QCOMPARE(readFile(home.storage.savedPath(original) + "/auth.json"), "synthetic-original-auth");
    QCOMPARE(readFile(home.storage.savedPath(original) + "/auth.json.bak"),
             "synthetic-backup-auth");
    QCOMPARE(readFile(home.storage.activePath() + "/nested/history"), "synthetic-history");
    QCOMPARE(readFile(home.storage.activePath() + "/state.sqlite-wal"), "synthetic-wal");
    QCOMPARE(readFile(home.storage.activePath() + "/state.sqlite-shm"), "synthetic-shm");
    QCOMPARE(readFile(home.storage.activePath() + "/config.toml"), "keep unchanged\n");
    QCOMPARE(permissions(home.storage.activePath() + "/.hidden"), mode_t(0640));
    writeFile(home.storage.activePath() + "/auth.json", "synthetic-work-auth");
    writeFile(home.storage.activePath() + "/nested/history", "work-history");
    home.manager.switchProfile(original);
    QCOMPARE(readFile(home.storage.activePath() + "/auth.json"), "synthetic-original-auth");
    QCOMPARE(readFile(home.storage.activePath() + "/nested/history"), "synthetic-history");
    home.manager.switchProfile(work);
    QCOMPARE(readFile(home.storage.activePath() + "/auth.json"), "synthetic-work-auth");
    QCOMPARE(readFile(home.storage.activePath() + "/nested/history"), "work-history");
    ProfileManager restarted(home.temporary.path());
    QCOMPARE(restarted.load().activeProfileId, work);
    StorageOperations failOnMutation;
    failOnMutation.save = [](const QString &, const QByteArray &) {
        throw ProfileError("Unexpected save");
    };
    failOnMutation.move = [](const QString &, const QString &) {
        throw ProfileError("Unexpected move");
    };
    ProfileManager noOp(home.temporary.path(), failOnMutation);
    noOp.switchProfile(work);
}

void ProfileTests::copyWithoutAuthorization()
{
    TestHome home;
    home.addProfile();
    home.manager.createProfile("Third");
    const auto state = home.manager.load();
    QCOMPARE(state.profiles.size(), 3);
    QCOMPARE(state.profile(state.activeProfileId).name, "Third");
    QVERIFY(!QFile::exists(home.storage.activePath() + "/auth.json"));
    QCOMPARE(readFile(home.storage.activePath() + "/nested/history"), "synthetic-history");
}

void ProfileTests::names()
{
    TestHome home;
    const auto original = home.manager.load().activeProfileId;
    home.manager.renameProfile(original, "Личный 🐍");
    QCOMPARE(home.manager.load().profile(original).name, "Личный 🐍");
    const auto work = home.addProfile();
    home.manager.renameProfile(original, "Personal");
    QVERIFY_THROWS_EXCEPTION(ProfileError, home.manager.renameProfile(work, "pERSONAL"));
    QVERIFY_THROWS_EXCEPTION(ProfileError, home.manager.renameProfile(work, " \t"));
    QVERIFY_THROWS_EXCEPTION(ProfileError, home.manager.renameProfile(work, "bad\nname"));
    QVERIFY_THROWS_EXCEPTION(ProfileError, home.manager.createProfile("personal"));
    home.manager.renameProfile(work, "  Work renamed  ");
    QCOMPARE(home.manager.load().profile(work).name, "Work renamed");
    QCOMPARE(readFile(home.storage.savedPath(original) + "/auth.json"), "synthetic-original-auth");
}

void ProfileTests::nativeRegistryWriteFailure()
{
    TestHome home;
    const auto original = home.manager.load().activeProfileId;
    const auto before = readFile(home.storage.registryPath());
    QVERIFY(chmod(QFile::encodeName(home.storage.rootPath()).constData(), 0500) == 0);
    bool rejected = false;
    try {
        home.manager.renameProfile(original, "Must not save");
    } catch (const ProfileError &) {
        rejected = true;
    }
    QVERIFY(chmod(QFile::encodeName(home.storage.rootPath()).constData(), 0700) == 0);
    QVERIFY(rejected);
    QCOMPARE(readFile(home.storage.registryPath()), before);
    QCOMPARE(home.manager.load().profile(original).name, "Default");
}

void ProfileTests::malformedRegistry_data()
{
    QTest::addColumn<QByteArray>("json");
    QTest::newRow("array") << QByteArray("[]");
    QTest::newRow("wrong-version") << QByteArray(R"({"version":2,"profiles":[]})");
    QTest::newRow("path-id") << QByteArray(
        R"({"version":1,"activeProfileId":"../outside","profiles":[{"id":"../outside","name":"X"}]})");
    const QString id = "965cc424-780a-4bd6-8cc6-601a918a4cd1";
    const auto profile = QString(R"({"id":"%1","name":"X"})").arg(id);
    QTest::newRow("duplicate-id")
        << QString(R"({"version":1,"activeProfileId":"%1","profiles":[%2,%2]})")
               .arg(id, profile)
               .toUtf8();
    QTest::newRow("bad-pending")
        << QString(R"({"version":1,"activeProfileId":"%1","profiles":[%2],"pendingSwitch":null})")
               .arg(id, profile)
               .toUtf8();
}

void ProfileTests::malformedRegistry()
{
    QFETCH(QByteArray, json);
    QVERIFY_THROWS_EXCEPTION(ProfileError, decodeRegistry(json));
}

void ProfileTests::symlinkRoots_data()
{
    QTest::addColumn<QString>("kind");
    for (const auto &kind : {"active", "root", "profiles", "container", "registry", "saved"}) {
        QTest::newRow(kind) << QString(kind);
    }
}

void ProfileTests::symlinkRoots()
{
    QFETCH(QString, kind);
    TestHome home;
    const auto original = home.manager.load().activeProfileId;
    home.addProfile();
    const QMap<QString, QString> paths{{"active", home.storage.activePath()},
                                       {"root", home.storage.rootPath()},
                                       {"profiles", home.storage.profilesPath()},
                                       {"container", home.storage.containerPath(original)},
                                       {"registry", home.storage.registryPath()},
                                       {"saved", home.storage.savedPath(original)}};
    const auto path = paths.value(kind);
    const auto moved = home.temporary.path() + "/outside";
    QVERIFY(rename(QFile::encodeName(path).constData(), QFile::encodeName(moved).constData()) == 0);
    QVERIFY(symlink(QFile::encodeName(moved).constData(), QFile::encodeName(path).constData()) ==
            0);
    QVERIFY_THROWS_EXCEPTION(ProfileError, home.manager.load());
    QVERIFY_THROWS_EXCEPTION(ProfileError, home.manager.createProfile("Other"));
    QVERIFY(QFile::exists(moved));
}

void ProfileTests::copyLinksAndSpecialEntries()
{
    TestHome home;
    const auto active = home.storage.activePath();
    const auto external = home.temporary.path() + "/external-secret";
    writeFile(external, "external-unchanged");
    QVERIFY(QFile::remove(active + "/auth.json"));
    QVERIFY(symlink(QFile::encodeName(external).constData(),
                    QFile::encodeName(active + "/auth.json").constData()) == 0);
    QVERIFY(symlink(QFile::encodeName(external).constData(),
                    QFile::encodeName(active + "/external-link").constData()) == 0);
    QVERIFY(symlink("missing-target", QFile::encodeName(active + "/dangling-link").constData()) ==
            0);
    QVERIFY(symlink("nested", QFile::encodeName(active + "/directory-link").constData()) == 0);
    QVERIFY(mkfifo(QFile::encodeName(active + "/runtime.fifo").constData(), 0600) == 0);
    const int socketFd = socket(AF_UNIX, SOCK_STREAM, 0);
    QVERIFY(socketFd >= 0);
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    const auto socketPath = QFile::encodeName(active + "/runtime.sock");
    QVERIFY(socketPath.size() < int(sizeof(address.sun_path)));
    memcpy(address.sun_path, socketPath.constData(), socketPath.size() + 1);
    const int bound = bind(socketFd, reinterpret_cast<sockaddr *>(&address), sizeof(address));
    close(socketFd);
    QVERIFY(bound == 0);
    const auto original = home.manager.load().activeProfileId;
    home.addProfile();
    QVERIFY(QFileInfo(active + "/external-link").isSymbolicLink());
    QVERIFY(QFileInfo(active + "/dangling-link").isSymbolicLink());
    QVERIFY(QFileInfo(active + "/directory-link").isSymbolicLink());
    QCOMPARE(QFileInfo(active + "/directory-link").symLinkTarget(), active + "/nested");
    QVERIFY(!QFileInfo(active + "/auth.json").isSymbolicLink());
    QVERIFY(!QFile::exists(active + "/auth.json"));
    QVERIFY(!QFile::exists(active + "/runtime.fifo"));
    QVERIFY(!QFile::exists(active + "/runtime.sock"));
    QVERIFY(QFile::exists(home.storage.savedPath(original) + "/runtime.fifo"));
    QVERIFY(QFile::exists(home.storage.savedPath(original) + "/runtime.sock"));
    QCOMPARE(readFile(external), "external-unchanged");
}

void ProfileTests::authorizationRemovalFailure()
{
    TestHome home;
    const auto original = home.manager.load().activeProfileId;
    QVERIFY(QFile::remove(home.storage.activePath() + "/auth.json"));
    QVERIFY(QDir().mkdir(home.storage.activePath() + "/auth.json"));
    writeFile(home.storage.activePath() + "/auth.json/keep", "do not remove");
    QVERIFY_THROWS_EXCEPTION(ProfileError, home.manager.createProfile("Other"));
    QCOMPARE(home.manager.load().profiles.size(), 1);
    QCOMPARE(home.manager.load().activeProfileId, original);
    QCOMPARE(readFile(home.storage.activePath() + "/auth.json/keep"), "do not remove");
}

void ProfileTests::copyReadFailure()
{
    TestHome home;
    home.manager.load();
    const auto path = home.storage.activePath() + "/unreadable";
    writeFile(path, "must remain");
    QVERIFY(chmod(QFile::encodeName(path).constData(), 0000) == 0);
    QVERIFY_THROWS_EXCEPTION(ProfileError, home.manager.createProfile("Other"));
    QVERIFY(chmod(QFile::encodeName(path).constData(), 0600) == 0);
    QCOMPARE(readFile(path), "must remain");
    QCOMPARE(home.manager.load().profiles.size(), 1);
    QCOMPARE(readFile(home.storage.activePath() + "/auth.json"), "synthetic-original-auth");
}

void ProfileTests::destinationCollision()
{
    TestHome home;
    const auto original = home.manager.load().activeProfileId;
    const auto work = home.addProfile();
    QVERIFY(QDir().mkdir(home.storage.savedPath(work)));
    writeFile(home.storage.savedPath(work) + "/collision", "preserve");
    QVERIFY_THROWS_EXCEPTION(ProfileError, home.manager.switchProfile(original));
    QCOMPARE(readFile(home.storage.savedPath(work) + "/collision"), "preserve");
    QCOMPARE(decodeRegistry(readFile(home.storage.registryPath())).activeProfileId, work);
}

void ProfileTests::savedProfileMissing()
{
    TestHome home;
    const auto original = home.manager.load().activeProfileId;
    home.addProfile();
    QVERIFY(QDir().rename(home.storage.savedPath(original), home.temporary.path() + "/preserved"));
    QVERIFY_THROWS_EXCEPTION(ProfileError, home.manager.load());
    QVERIFY_THROWS_EXCEPTION(ProfileError, home.manager.createProfile("Other"));
    QVERIFY(QFile::exists(home.temporary.path() + "/preserved/auth.json"));
}

void ProfileTests::orphanIgnored()
{
    TestHome home;
    const auto original = home.manager.load().activeProfileId;
    const auto orphan = QUuid::createUuid().toString(QUuid::WithoutBraces);
    home.storage.createContainer(orphan);
    writeFile(home.storage.containerPath(orphan) + "/partial", "keep");
    ProfileManager restarted(home.temporary.path());
    QCOMPARE(restarted.load().profiles.size(), 1);
    QCOMPARE(restarted.load().activeProfileId, original);
    restarted.createProfile("Work");
    QCOMPARE(readFile(home.storage.containerPath(orphan) + "/partial"), "keep");
    QVERIFY(restarted.load().activeProfileId != orphan);
}

void ProfileTests::unexpectedContainerData()
{
    TestHome home;
    const auto original = home.manager.load().activeProfileId;
    const auto unexpected = home.storage.containerPath(original) + "/unexpected";
    writeFile(unexpected, "keep");
    QVERIFY_THROWS_EXCEPTION(ProfileError, home.manager.load());
    QVERIFY_THROWS_EXCEPTION(ProfileError, home.manager.createProfile("Other"));
    QCOMPARE(readFile(unexpected), "keep");
}

QTEST_GUILESS_MAIN(ProfileTests)
#include "ProfileTests.moc"
