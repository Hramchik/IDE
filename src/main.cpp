#include "app/MainWindow.h"

#include <QApplication>
#include <QSettings>

int main(int argc, char *argv[]) {
    QCoreApplication::setOrganizationName("Hramchik");
    QCoreApplication::setApplicationName("IDE");
    QSettings::setDefaultFormat(QSettings::IniFormat);

    QApplication app(argc, argv);
    MainWindow window;
    window.setWindowTitle("IDE");
    window.resize(1200, 800);
    window.show();
    return app.exec();
}