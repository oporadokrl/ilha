#pragma once

#include <QObject>
#include <QRectF>

class QWindow;

// Puts the island's window on the desktop as an overlay rather than a tiled
// window: a layer-shell surface at the top centre, under the bar, that takes
// the keyboard only once clicked. The window is larger than the island and
// clear, so it only takes the pointer where the island is drawn.
class Surface : public QObject {
    Q_OBJECT

public:
    explicit Surface(QObject *parent = nullptr) : QObject(parent) {}

    // Before the window is first shown. Without Wayland (offscreen, in a
    // test) the window stays an ordinary one.
    static void attach(QWindow *window);

    // The part of the window that takes the pointer, in window coordinates.
    Q_INVOKABLE void setInputRegion(QWindow *window, const QRectF &rect);
};
