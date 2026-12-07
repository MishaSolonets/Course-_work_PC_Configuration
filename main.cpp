#include "mainwindow.h"

#include <QApplication>
#include <QFile>
#include <QIcon>

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);
    app.setStyle(QStringLiteral("Fusion"));
    app.setWindowIcon(QIcon(QStringLiteral(":/assets/icon.ico")));
    app.setApplicationName(QStringLiteral("PC Configuration Viewer"));
    app.setApplicationVersion(QStringLiteral("1.0"));

    QFile styleFile(QStringLiteral(":/styles/dark_theme.qss"));
    if (styleFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        app.setStyleSheet(QString::fromUtf8(styleFile.readAll()));
    }

    MainWindow w;
    w.show();
    return app.exec();
}
