#include "MainWindow.h"
#include "ProfileManager.h"

#include <QApplication>
#include <QDir>

int main(int argc, char *argv[])
{
    QApplication application(argc, argv);
    QApplication::setApplicationName("Codex Profile Manager");
    QApplication::setOrganizationName("WhisperingWind");
    QApplication::setApplicationVersion("1.0");
    ProfileManager manager(QDir::homePath());
    MainWindow window(manager);
    window.show();
    return application.exec();
}
