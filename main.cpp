#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QQuickWindow>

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

    // Значок окна. QGuiApplication::setWindowIcon() не существует (это API
    // QApplication), поэтому иконка ставится каждому корневому окну: её видят
    // файловый менеджер, переключатель окон и панель задач, если виджет в неё
    // когда-нибудь попадёт.
    const QIcon icon(QStringLiteral(":/icon.png"));
    for (QObject *root : engine.rootObjects()) {
        if (auto *window = qobject_cast<QQuickWindow *>(root))
            window->setIcon(icon);
    }

    return app.exec();
}
