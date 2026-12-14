#include "PopupHelper.h"

#include <QGuiApplication>
#include <QWindow>

#ifdef Q_OS_WIN
#  include <windows.h>
#else
#  include <QDebug>
#endif

void PopupHelper::raiseOnTop() const
{
    const QList<QWindow *> windows = QGuiApplication::topLevelWindows();
    for (QWindow *window : windows) {
        // Сравниваем тип окна, а не биты флагов: Qt::Tool (0xb) делит бит 0x8
        // с Qt::Popup (0x9), поэтому "flags & Qt::Popup" истинно и для самого
        // виджета — он бы тоже уехал в верхний слой.
        if (!window->isVisible() || window->type() != Qt::Popup)
            continue;

#ifdef Q_OS_WIN
        // HWND_TOPMOST переносит окно на верх верхнего слоя, даже если стиль
        // WS_EX_TOPMOST уже установлен.
        SetWindowPos(reinterpret_cast<HWND>(window->winId()), HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
#else
        // В X11 окно Qt::Popup создаётся с override-redirect, то есть и так
        // лежит выше всех управляемых окон и виджета в частности. Явный raise
        // держит попап выше соседних попапов (например, подменю, которое ещё
        // закрывается) и на других платформах ничего не ломает.
        window->raise();
#endif
    }
}

void PopupHelper::setAlwaysOnTop(bool on) const
{
#ifdef Q_OS_WIN
    const QList<QWindow *> windows = QGuiApplication::topLevelWindows();
    for (QWindow *window : windows) {
        if (!window->isVisible() || window->type() == Qt::Popup)
            continue;

        SetWindowPos(reinterpret_cast<HWND>(window->winId()),
                     on ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
#else
    // В протоколе Wayland нет состояния «поверх всех»: порядок окон
    // определяет только композитор, поэтому пункт меню там работать не может.
    if (QGuiApplication::platformName().startsWith(QLatin1String("wayland"))) {
        static bool warned = false;
        if (!warned) {
            warned = true;
            qWarning("SysMon: режим «поверх всех окон» не поддерживается в Wayland");
        }
    }

    const QList<QWindow *> windows = QGuiApplication::topLevelWindows();
    for (QWindow *window : windows) {
        if (!window->isVisible() || window->type() == Qt::Popup)
            continue;

        const Qt::WindowFlags flags =
                on ? (window->flags() | Qt::WindowStaysOnTopHint)
                   : (window->flags() & ~Qt::WindowStaysOnTopHint);
        if (flags == window->flags())
            continue;

        // В X11 QXcbWindow превращает смену флага в клиентское сообщение
        // _NET_WM_STATE, и оконный менеджер переносит уже отображённое окно
        // между обычным слоем и слоем _NET_WM_STATE_ABOVE на месте. Цикл
        // hide()/show() не нужен: он дал бы мигание и отобрал фокус. Смена
        // флага из QML, пока окно скрыто, здесь тоже не работает — поэтому
        // в Main.qml вызов отложен на проход цикла событий.
        window->setFlags(flags);
    }
#endif
}
