#include "app/MainWindow.h"

#include <QApplication>
#include <QSettings>

int main(int argc, char *argv[]) {
    QCoreApplication::setOrganizationName("Hramchik");
    QCoreApplication::setApplicationName("IDE");
    QCoreApplication::setApplicationVersion(IDE_VERSION);
    QSettings::setDefaultFormat(QSettings::IniFormat);

    QApplication app(argc, argv);
    MainWindow window;
    window.show();
    return app.exec();
}