#include "MainWindow.h"

#include <QApplication>
#include <QCloseEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>
#include <memory>

namespace {
const QString closedWarning =
    "Close Codex / ChatGPT and any tools using ~/.codex before continuing. "
    "The application does not check whether they are running.";

class BusyDialog : public QDialog
{
public:
    explicit BusyDialog(QWidget *parent) : QDialog(parent)
    {
        setWindowTitle("Working…");
        setWindowModality(Qt::ApplicationModal);
        setWindowFlag(Qt::WindowCloseButtonHint, false);
    }

    void reject() override
    {
        // Once started, a filesystem operation must finish before the window can close.
    }

protected:
    void closeEvent(QCloseEvent *event) override
    {
        event->ignore();
    }
};

std::optional<QString> requestNewName(QWidget *parent)
{
    QDialog dialog(parent);
    dialog.setWindowTitle("Create profile");
    auto *layout = new QVBoxLayout(&dialog);
    auto *explanation = new QLabel(
        "Copies the current local data, including history and memory. Only auth.json and "
        "auth.json.bak are removed from the copy; other credentials may remain.\n\n"
        "You are responsible for having permission to transfer this data to another account. "
        "External symlink targets and data outside ~/.codex remain shared.",
        &dialog);
    explanation->setWordWrap(true);
    layout->addWidget(explanation);
    auto *form = new QFormLayout;
    auto *name = new QLineEdit(&dialog);
    form->addRow("Profile name", name);
    layout->addLayout(form);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, &dialog);
    auto *create = buttons->addButton("Create & Switch", QDialogButtonBox::AcceptRole);
    create->setEnabled(false);
    QObject::connect(name, &QLineEdit::textChanged, create, [create](const QString &text) {
        create->setEnabled(!text.trimmed().isEmpty());
    });
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted) {
        return std::nullopt;
    }
    return name->text().trimmed();
}
} // namespace

MainWindow::MainWindow(ProfileManager &manager, QWidget *parent)
    : QMainWindow(parent), manager_(manager)
{
    buildUi();
    qApp->installEventFilter(this);
    QTimer::singleShot(0, this, [this] {
        refresh(true);
    });
}

MainWindow::~MainWindow()
{
    // closeEvent and Quit are blocked while busy; waiting also protects application teardown.
    if (worker_) {
        worker_->wait();
    }
}

void MainWindow::buildUi()
{
    setWindowTitle("Codex Profile Manager");
    auto *content = new QWidget(this);
    auto *layout = new QVBoxLayout(content);
    layout->addWidget(new QLabel("Current profile", content));
    auto *currentRow = new QHBoxLayout;
    current_ = new QLabel(content);
    current_->setTextFormat(Qt::PlainText);
    current_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    currentRow->addWidget(current_, 1);
    renameCurrent_ = new QPushButton("Rename…", content);
    currentRow->addWidget(renameCurrent_);
    layout->addLayout(currentRow);
    auto *path = new QLabel(manager_.activePath(), content);
    path->setTextFormat(Qt::PlainText);
    path->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(path);
    layout->addWidget(new QLabel("Available profiles", content));
    profiles_ = new QListWidget(content);
    layout->addWidget(profiles_);
    auto *actions = new QHBoxLayout;
    create_ = new QPushButton("Create profile…", content);
    renameSelected_ = new QPushButton("Rename…", content);
    switch_ = new QPushButton("Switch", content);
    actions->addWidget(create_);
    actions->addStretch();
    actions->addWidget(renameSelected_);
    actions->addWidget(switch_);
    layout->addLayout(actions);
    status_ = new QLabel(content);
    status_->setWordWrap(true);
    status_->setTextFormat(Qt::PlainText);
    layout->addWidget(status_);
    recover_ = new QPushButton("Recover unfinished switch…", content);
    layout->addWidget(recover_);
    auto *close = new QDialogButtonBox(QDialogButtonBox::Close, content);
    layout->addWidget(close);
    setCentralWidget(content);
    connect(close, &QDialogButtonBox::rejected, this, &QWidget::close);
    connect(create_, &QPushButton::clicked, this, &MainWindow::createProfile);
    connect(switch_, &QPushButton::clicked, this, &MainWindow::switchProfile);
    connect(recover_, &QPushButton::clicked, this, &MainWindow::recover);
    connect(profiles_, &QListWidget::itemSelectionChanged, this, &MainWindow::updateActions);
    connect(renameCurrent_, &QPushButton::clicked, this, [this] {
        renameProfile(state_->activeProfileId);
    });
    connect(renameSelected_, &QPushButton::clicked, this, [this] {
        renameProfile(profiles_->currentItem()->data(Qt::UserRole).toString());
    });
    resize(520, 360);
    updateActions();
}

void MainWindow::refresh(bool offerRecovery)
{
    state_.reset();
    profiles_->clear();
    current_->clear();
    try {
        state_ = manager_.load();
        if (state_->pendingSwitch) {
            current_->setText("Unfinished switch — recovery required");
            status_->setText("Do not open Codex until recovery. Confirm that Codex is closed to "
                             "recover the interrupted operation.");
        } else {
            current_->setText(state_->profile(state_->activeProfileId).name);
            status_->clear();
            for (const auto &profile : state_->profiles) {
                if (profile.id != state_->activeProfileId) {
                    auto *item = new QListWidgetItem(profile.name, profiles_);
                    item->setData(Qt::UserRole, profile.id);
                }
            }
        }
    } catch (const ProfileError &error) {
        state_.reset();
        status_->setText(QString::fromUtf8(error.what()));
    }
    updateActions();
    if (offerRecovery && state_ && state_->pendingSwitch) {
        recover();
    }
}

void MainWindow::updateActions()
{
    const bool pending = state_ && state_->pendingSwitch.has_value();
    const bool ready = state_ && !pending && !worker_;
    create_->setEnabled(ready);
    renameCurrent_->setEnabled(ready);
    switch_->setEnabled(ready && profiles_->currentItem());
    renameSelected_->setEnabled(ready && profiles_->currentItem());
    recover_->setVisible(pending);
    recover_->setEnabled(pending && !worker_);
}

bool MainWindow::confirmClosed()
{
    QMessageBox warning(QMessageBox::Warning, "Before continuing", closedWarning,
                        QMessageBox::NoButton, this);
    const auto *proceed = warning.addButton("Continue", QMessageBox::AcceptRole);
    auto *cancel = warning.addButton("Cancel", QMessageBox::RejectRole);
    warning.setDefaultButton(cancel);
    warning.setEscapeButton(cancel);
    warning.exec();
    return warning.clickedButton() == proceed;
}

void MainWindow::createProfile()
{
    const auto name = requestNewName(this);
    if (!name) {
        return;
    }
    try {
        validateProfileName(*name, state_->profiles);
    } catch (const ProfileError &error) {
        QMessageBox::warning(this, "Invalid name", QString::fromUtf8(error.what()));
        return;
    }
    if (confirmClosed()) {
        runOperation(
            [this, name](const ProfileProgress &progress) {
                manager_.createProfile(*name, progress);
            },
            "Profile created and activated. Open Codex to sign in.");
    }
}

void MainWindow::switchProfile()
{
    const auto id = profiles_->currentItem()->data(Qt::UserRole).toString();
    const auto name = state_->profile(id).name;
    if (confirmClosed()) {
        runOperation(
            [this, id](const ProfileProgress &progress) {
                manager_.switchProfile(id, progress);
            },
            "Profile switched to " + name + ". You can now open Codex.");
    }
}

void MainWindow::renameProfile(const QString &id)
{
    bool accepted = false;
    const auto name = QInputDialog::getText(this, "Rename profile", "Profile name",
                                            QLineEdit::Normal, state_->profile(id).name, &accepted);
    if (accepted && confirmClosed()) {
        runOperation(
            [this, id, name](const ProfileProgress &progress) {
                manager_.renameProfile(id, name, progress);
            },
            "Profile renamed.");
    }
}

void MainWindow::recover()
{
    if (confirmClosed()) {
        runOperation(
            [this](const ProfileProgress &progress) {
                manager_.recover(progress);
            },
            "Recovery completed. You can now open Codex.");
    }
}

void MainWindow::showProgress()
{
    progress_ = new BusyDialog(this);
    auto *layout = new QVBoxLayout(progress_);
    auto *label = new QLabel("Preparing operation…", progress_);
    label->setTextFormat(Qt::PlainText);
    layout->addWidget(label);
    auto *bar = new QProgressBar(progress_);
    bar->setRange(0, 0);
    layout->addWidget(bar);
    connect(this, &MainWindow::stageChanged, label, &QLabel::setText, Qt::QueuedConnection);
    progress_->show();
}

void MainWindow::runOperation(Operation operation, const QString &success)
{
    if (worker_) {
        return;
    }
    auto error = std::make_shared<QString>();
    worker_ = QThread::create([this, operation = std::move(operation), error] {
        try {
            operation([this](const QString &stage) {
                emit stageChanged(stage);
            });
        } catch (const std::exception &exception) {
            *error = QString::fromUtf8(exception.what());
        }
    });
    worker_->setParent(this);
    connect(
        worker_, &QThread::finished, this,
        [this, error, success] {
            worker_->wait();
            worker_->deleteLater();
            worker_ = nullptr;
            progress_->accept();
            progress_->deleteLater();
            progress_ = nullptr;
            centralWidget()->setEnabled(true);
            refresh();
            const auto message = error->isEmpty() ? success : *error;
            QMessageBox result(error->isEmpty() ? QMessageBox::Information : QMessageBox::Warning,
                               "Codex Profile Manager", message, QMessageBox::Ok, this);
            result.setTextFormat(Qt::PlainText);
            result.exec();
        },
        Qt::QueuedConnection);
    updateActions();
    // Disable editing and the Close button as well as showing an application-modal dialog.
    centralWidget()->setEnabled(false);
    showProgress();
    worker_->start();
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (worker_) {
        event->ignore();
    } else {
        event->accept();
    }
}

bool MainWindow::eventFilter(QObject *object, QEvent *event)
{
    if (worker_ && object == qApp && event->type() == QEvent::Quit) {
        return true;
    }
    return QMainWindow::eventFilter(object, event);
}
