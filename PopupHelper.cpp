#include "PopupHelper.h"

#include <QGuiApplication>
#include <QWindow>

#ifdef Q_OS_WIN
#  include <windows.h>
#else
#  include <QDebug>
#endif

namespace {

QWindow *windowFromObject(QObject *object)
{
    return qobject_cast<QWindow *>(object);
}

// Попап принадлежит виджету, если он сам или его родительская цепочка
// попапов имеет transient-родителем окно виджета.
bool isWidgetPopup(const QWindow *window, const QWindow *target)
{
    if (!window || !target || window == target || window->type() != Qt::Popup)
        return false;

    for (const QWindow *parent = window->transientParent(); parent;
         parent = parent->transientParent()) {
        if (parent == target)
            return true;
        if (parent->type() != Qt::Popup)
            break;
    }
    return false;
}

#ifdef Q_OS_WIN
bool isTopmost(const QWindow *window)
{
    return (GetWindowLongPtr(reinterpret_cast<HWND>(window->winId()), GWL_EXSTYLE)
            & WS_EX_TOPMOST) != 0;
}

void setTopmost(QWindow *window, bool on)
{
    if (!window->handle())
        return;

    SetWindowPos(reinterpret_cast<HWND>(window->winId()),
                 on ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}
#endif

} // namespace

void PopupHelper::raiseOnTop(QObject *windowObject) const
{
    QWindow *target = windowFromObject(windowObject);
    if (!target)
        return;

#ifdef Q_OS_WIN
    const bool topmost = isTopmost(target);
#endif

    const QList<QWindow *> windows = QGuiApplication::topLevelWindows();
    for (QWindow *window : windows) {
        if (!window->isVisible() || !isWidgetPopup(window, target))
            continue;

#ifdef Q_OS_WIN
        // HWND_TOPMOST/HWND_NOTOPMOST переносит попап в нужный слой, даже
        // если он уже был в противоположном.
        setTopmost(window, topmost);
#else
        // В X11 окно Qt::Popup создаётся с override-redirect, то есть и так
        // лежит выше всех управляемых окон и виджета в частности. Явный raise
        // держит попап выше соседних попапов (например, подменю, которое ещё
        // закрывается) и на других платформах ничего не ломает.
        window->raise();
#endif
    }
}

bool PopupHelper::isAlwaysOnTopSupported() const
{
#ifdef Q_OS_WIN
    return true;
#else
    if (!QGuiApplication::platformName().startsWith(QLatin1String("wayland")))
        return true;

    // В протоколе Wayland нет состояния «поверх всех»: порядок окон
    // определяет только композитор.
    static bool warned = false;
    if (!warned) {
        warned = true;
        qWarning("SysMon: режим «поверх всех окон» не поддерживается в Wayland");
    }
    return false;
#endif
}

void PopupHelper::setAlwaysOnTop(QObject *windowObject, bool on) const
{
    QWindow *target = windowFromObject(windowObject);
    if (!target || !isAlwaysOnTopSupported())
        return;

#ifdef Q_OS_WIN
    const QList<QWindow *> windows = QGuiApplication::topLevelWindows();
    for (QWindow *window : windows) {
        const bool isTarget = (window == target);
        if (!isTarget && !isWidgetPopup(window, target))
            continue;

        if (isTarget) {
            if (window->isVisible())
                setTopmost(window, on);
            continue;
        }

        // Скрытый QQuickPopupWindow переиспользуется при следующем открытии
        // меню, поэтому снимать WS_EX_TOPMOST нужно и с него.
        if (!on || window->isVisible())
            setTopmost(window, on);
    }
#else
    const Qt::WindowFlags flags =
            on ? (target->flags() | Qt::WindowStaysOnTopHint)
               : (target->flags() & ~Qt::WindowStaysOnTopHint);
    if (flags == target->flags() || !target->isVisible())
        return;

    // В X11 QXcbWindow превращает смену флага в клиентское сообщение
    // _NET_WM_STATE, и оконный менеджер переносит уже отображённое окно
    // между обычным слоем и слоем _NET_WM_STATE_ABOVE на месте. Цикл
    // hide()/show() не нужен: он дал бы мигание и отобрал фокус. Смена
    // флага из QML, пока окно скрыто, здесь тоже не работает — поэтому
    // в Main.qml вызов отложен на проход цикла событий.
    target->setFlags(flags);
#endif
}
