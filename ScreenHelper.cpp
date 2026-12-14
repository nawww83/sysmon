#include "ScreenHelper.h"

#include <QGuiApplication>
#include <QScreen>

#include <limits>

QRect ScreenHelper::primaryAvailableGeometry() const
{
    if (const QScreen *screen = QGuiApplication::primaryScreen())
        return screen->availableGeometry();
    return QRect(0, 0, 1920, 1080);
}

QRect ScreenHelper::availableGeometryFor(int x, int y, int w, int h) const
{
    const QRect rect(x, y, w, h);
    const QList<QScreen *> screens = QGuiApplication::screens();

    for (const QScreen *screen : screens) {
        if (screen->availableGeometry().intersects(rect))
            return screen->availableGeometry();
    }

    // Nothing intersects: fall back to the screen closest to the rectangle.
    const QPoint center = rect.center();
    const QScreen *nearest = nullptr;
    qint64 bestDistance = std::numeric_limits<qint64>::max();
    for (const QScreen *screen : screens) {
        const QPoint delta = screen->availableGeometry().center() - center;
        const qint64 distance = qint64(delta.x()) * delta.x() + qint64(delta.y()) * delta.y();
        if (distance < bestDistance) {
            bestDistance = distance;
            nearest = screen;
        }
    }

    return nearest ? nearest->availableGeometry() : primaryAvailableGeometry();
}
