#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickStyle>

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);

    QGuiApplication::setOrganizationName(QStringLiteral("SysMon"));
    QGuiApplication::setOrganizationDomain(QStringLiteral("sysmon.local"));
    QGuiApplication::setApplicationName(QStringLiteral("SysMonWidget"));
    QGuiApplication::setApplicationDisplayName(QStringLiteral("SysMon"));
    QGuiApplication::setApplicationVersion(QStringLiteral("1.0.0"));

    // Basic style keeps the context menu styling predictable and light-weight.
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    QQmlApplicationEngine engine;
    QObject::connect(
        &engine,
        &QQmlApplicationEngine::objectCreationFailed,
        &app,
        []() { QCoreApplication::exit(-1); },
        Qt::QueuedConnection);
    engine.loadFromModule("SysMon", "Main");

    return app.exec();
}
