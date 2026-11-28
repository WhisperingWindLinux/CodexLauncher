#include "MainWindow.h"
#include "TestSupport.h"

#include <QApplication>
#include <QDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSemaphore>
#include <QTest>
#include <QTimer>
#include <atomic>

namespace {
QPushButton *button(QWidget *widget, const QString &text)
{
    for (auto *candidate : widget->findChildren<QPushButton *>()) {
        if (candidate->text() == text) {
            return candidate;
        }
    }
    return nullptr;
}

void answerCreationDialog(bool cancelName, bool cancelWarning)
{
    auto *modal = qobject_cast<QDialog *>(QApplication::activeModalWidget());
    if (!modal) {
        return;
    }
    if (auto *message = qobject_cast<QMessageBox *>(modal)) {
        if (message->text().startsWith("Close Codex / ChatGPT")) {
            button(modal, cancelWarning ? "Cancel" : "Continue")->click();
        } else {
            message->accept();
        }
    } else if (modal->windowTitle() == "Create profile") {
        if (cancelName) {
            modal->reject();
        } else {
            modal->findChild<QLineEdit *>()->setText("Work");
            button(modal, "Create & Switch")->click();
        }
    }
}
} // namespace

class WindowTests : public QObject
{
    Q_OBJECT

private slots:
    void creationCancel_data();
    void creationCancel();
    void switchCancel();
    void workerKeepsGuiResponsive();
};

void WindowTests::creationCancel_data()
{
    QTest::addColumn<bool>("cancelName");
    QTest::newRow("cancel-name") << true;
    QTest::newRow("cancel-warning") << false;
}

void WindowTests::creationCancel()
{
    QFETCH(bool, cancelName);
    TestHome home;
    home.manager.load();
    const auto before = readFile(home.storage.registryPath());
    MainWindow window(home.manager);
    window.show();
    QCoreApplication::processEvents();
    QTimer answer;
    connect(&answer, &QTimer::timeout, this, [cancelName] {
        answerCreationDialog(cancelName, true);
    });
    answer.start(5);
    button(&window, "Create profile…")->click();
    QCOMPARE(readFile(home.storage.registryPath()), before);
    QCOMPARE(home.manager.load().profiles.size(), 1);
    QCOMPARE(QDir(home.storage.profilesPath()).entryList(QDir::Dirs | QDir::NoDotAndDotDot).size(),
             1);
    QVERIFY(window.centralWidget()->isEnabled());
}

void WindowTests::switchCancel()
{
    TestHome home;
    home.addProfile();
    const auto before = readFile(home.storage.registryPath());
    MainWindow window(home.manager);
    window.show();
    QCoreApplication::processEvents();
    window.findChild<QListWidget *>()->setCurrentRow(0);
    QTimer::singleShot(0, this, [] {
        auto *modal = QApplication::activeModalWidget();
        button(modal, "Cancel")->click();
    });
    button(&window, "Switch")->click();
    QCOMPARE(readFile(home.storage.registryPath()), before);
    QVERIFY(window.centralWidget()->isEnabled());
}

void WindowTests::workerKeepsGuiResponsive()
{
    TestHome home;
    home.manager.load();
    QSemaphore entered;
    QSemaphore proceed;
    std::atomic<bool> hold{true};
    StorageOperations operations;
    operations.save = [&](const QString &path, const QByteArray &data) {
        if (hold.exchange(false)) {
            entered.release();
            proceed.acquire();
        }
        ProfileFiles::atomicWrite(path, data);
    };
    ProfileManager manager(home.temporary.path(), operations);
    MainWindow window(manager);

    struct ReleaseOnExit
    {
        QSemaphore &semaphore;

        ~ReleaseOnExit()
        {
            semaphore.release();
        }
    } guard{proceed};

    window.show();
    QCoreApplication::processEvents();
    QTimer answer;
    connect(&answer, &QTimer::timeout, this, [] {
        answerCreationDialog(false, false);
    });
    answer.start(5);
    button(&window, "Create profile…")->click();
    QTRY_VERIFY_WITH_TIMEOUT(entered.available() > 0, 3000);
    QVERIFY(!window.centralWidget()->isEnabled());
    QVERIFY(!window.close());
    QVERIFY(window.isVisible());
    auto *progress = qobject_cast<QDialog *>(QApplication::activeModalWidget());
    QVERIFY(progress);
    progress->reject();
    QVERIFY(progress->isVisible());
    QEvent quit(QEvent::Quit);
    QCoreApplication::sendEvent(qApp, &quit);
    QVERIFY(window.isVisible());
    bool timerRan = false;
    QTimer::singleShot(0, this, [&timerRan] {
        timerRan = true;
    });
    QTRY_VERIFY_WITH_TIMEOUT(timerRan, 1000);
    proceed.release();
    QTRY_VERIFY_WITH_TIMEOUT(window.centralWidget()->isEnabled(), 3000);
    const auto state = home.manager.load();
    QCOMPARE(state.profiles.size(), 2);
    QCOMPARE(state.profile(state.activeProfileId).name, "Work");
    QVERIFY(!QFile::exists(home.storage.activePath() + "/auth.json"));
}

QTEST_MAIN(WindowTests)
#include "WindowTests.moc"
