#pragma once

#include <QObject>
#include <QRect>
#include <QtQmlIntegration/qqmlintegration.h>

/*!
 * \brief Small helper exposing QScreen geometry data to QML.
 *
 * The QML Screen type does not expose availableGeometry(), which is needed to
 * restore the widget position in a sane place on multi-monitor setups.
 */
class ScreenHelper : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    explicit ScreenHelper(QObject *parent = nullptr)
        : QObject(parent)
    {
    }

    Q_INVOKABLE QRect primaryAvailableGeometry() const;
    Q_INVOKABLE QRect availableGeometryFor(int x, int y, int w, int h) const;
};
