#include "app/MainWindow.h"

#include "languages/LanguageRegistry.h"

#include <QApplication>
#include <QSettings>


int main(int argc, char *argv[]) {
    QCoreApplication::setOrganizationName("Assembly");
    QCoreApplication::setApplicationName("IDE");
    QCoreApplication::setApplicationVersion(IDE_VERSION);
    QSettings::setDefaultFormat(QSettings::IniFormat);

    QApplication app(argc, argv);
    LanguageRegistry::instance().loadFrom(QCoreApplication::applicationDirPath() + "/languages");
    MainWindow window;
    window.show();
    return app.exec();
}