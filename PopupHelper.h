#pragma once

#include <QObject>
#include <QtQmlIntegration/qqmlintegration.h>

/*!
 * \brief Держит попапы выше окна виджета, когда тот «поверх всех».
 *
 * Окно виджета живёт в верхнем слое окон, и попап, созданный через
 * Popup.Window, тоже показывается в своём верхнем окне. Windows не задаёт
 * порядок *внутри* верхнего слоя, поэтому меню иногда оказывается под
 * виджетом и его первые пункты прячутся за панелью. Повторное перемещение
 * попапа на верх слоя это исправляет.
 */
class PopupHelper : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit PopupHelper(QObject *parent = nullptr)
        : QObject(parent)
    {
    }

    Q_INVOKABLE void raiseOnTop() const;

    /*!
     * \brief Переносит окно виджета в верхний слой или выводит из него.
     *
     * Windows: используется Win32, а не Qt::WindowStaysOnTopHint, потому что
     * сохранённое состояние «не поверх» применяется, пока окно ещё скрыто, а
     * QQuickWindow игнорирует смену флага до первого показа — из-за этого
     * после перезапуска виджет оставался поверх всех.
     *
     * X11: флаг выставляется через QWindow::setFlags() уже после показа окна;
     * Qt превращает его в _NET_WM_STATE_ABOVE, и оконный менеджер переносит
     * отображённое окно между слоями на месте. В Wayland такого состояния нет,
     * поэтому там вызов может только предупредить в лог.
     */
    Q_INVOKABLE void setAlwaysOnTop(bool on) const;
};
