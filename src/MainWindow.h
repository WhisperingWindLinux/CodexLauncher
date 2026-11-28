#pragma once

#include "ProfileManager.h"

#include <QMainWindow>

class QDialog;
class QLabel;
class QListWidget;
class QPushButton;
class QThread;

class MainWindow : public QMainWindow
{
    Q_OBJECT

public:
    explicit MainWindow(ProfileManager &manager, QWidget *parent = nullptr);
    ~MainWindow() override;

signals:
    void stageChanged(const QString &stage);

protected:
    void closeEvent(QCloseEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    using Operation = std::function<void(const ProfileProgress &)>;

    void buildUi();
    void refresh(bool offerRecovery = false);
    void updateActions();
    bool confirmClosed();
    void createProfile();
    void switchProfile();
    void renameProfile(const QString &id);
    void recover();
    void runOperation(Operation operation, const QString &success);
    void showProgress();

    ProfileManager &manager_;
    std::optional<ProfileRegistry> state_;
    QLabel *current_ = nullptr;
    QLabel *status_ = nullptr;
    QListWidget *profiles_ = nullptr;
    QPushButton *create_ = nullptr;
    QPushButton *switch_ = nullptr;
    QPushButton *renameCurrent_ = nullptr;
    QPushButton *renameSelected_ = nullptr;
    QPushButton *recover_ = nullptr;
    QThread *worker_ = nullptr;
    QDialog *progress_ = nullptr;
};
