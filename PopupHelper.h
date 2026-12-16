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

    /*!
     * \brief Поднимает попапы, принадлежащие окну виджета.
     *
     * На Windows попап переносится в тот же слой, что и окно виджета: в
     * верхний, если виджет «поверх всех», и в обычный — если нет. Иначе
     * переиспользуемое окно попапа сохраняло бы WS_EX_TOPMOST.
     */
    Q_INVOKABLE void raiseOnTop(QObject *windowObject) const;

    /*!
     * \brief Переносит окно виджета и его попапы в верхний слой или выводит
     *        из него.
     *
     * Windows: используется Win32, а не Qt::WindowStaysOnTopHint, потому что
     * сохранённое состояние «не поверх» применяется, пока окно ещё скрыто, а
     * QQuickWindow игнорирует смену флага до первого показа — из-за этого
     * после перезапуска виджет оставался поверх всех.
     *
     * X11: флаг выставляется через QWindow::setFlags() уже после показа окна;
     * Qt превращает его в _NET_WM_STATE_ABOVE, и оконный менеджер переносит
     * отображённое окно между слоями на месте. В Wayland такого состояния нет,
     * поэтому там вызов не выполняется.
     */
    Q_INVOKABLE void setAlwaysOnTop(QObject *windowObject, bool on) const;

    /*!
     * \brief Поддерживает ли текущая платформа режим «поверх всех окон».
     *
     * В Wayland один раз пишет предупреждение в лог.
     */
    Q_INVOKABLE bool isAlwaysOnTopSupported() const;
};
