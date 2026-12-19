#pragma once

#include <QLocalSocket>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QRectF>
#include <QTimer>

class QWindow;

// Puts the island's window on the desktop as an overlay rather than a tiled
// window: a layer-shell surface at the top centre, over the bar, that takes
// the keyboard only once clicked. The window is larger than the island and
// clear, so it only takes the pointer where the island is drawn.
namespace LayerShellQt {
class Window;
}

class Surface : public QObject {
    Q_OBJECT

public:
    explicit Surface(QObject *parent = nullptr) : QObject(parent) {}

    // Before the window is first shown. Without Wayland (offscreen, in a
    // test) the window stays an ordinary one.
    static void attach(QWindow *window);

    // At the foot of the screen rather than the top (the settings' position).
    Q_INVOKABLE void setBottom(QWindow *window, bool on);
    // Against the edge itself, with no margin.
    Q_INVOKABLE void setFlush(QWindow *window, bool on);

    // The part of the window that takes the pointer, in window coordinates.
    Q_INVOKABLE void setInputRegion(QWindow *window, const QRectF &rect);

    // Whether it takes the keyboard. Only while opened on purpose: with
    // Hyprland's focus following the mouse, a pointer passing over the bar
    // would otherwise take the keyboard from the window being typed in.
    // Exclusive: the keyboard at once, for a field to write in.
    Q_INVOKABLE void setKeyboard(QWindow *window, bool on, bool exclusive = false);

    // On Hyprland, keeps the island over the bar. Surfaces in one layer stack
    // in the order they were made, so a bar made again (the shell restarted)
    // covers the island and takes its pointer: when another layer opens, the
    // island looks, and if anything sits over it in its layer, it is made
    // again on top.
    void keepOnTop(QWindow *window);

    // Whether `hyprctl layers -j` puts another surface over `name` in the
    // top layer, on the monitor `name` is on.
    static bool covered(const QByteArray &layers, const QString &name);

private:
    QPointer<QWindow> m_window;
    QLocalSocket m_events;
    QTimer m_settle;
    QTimer m_reconnect;
    QProcess m_layers;

private:
    static bool s_bottom;
    static bool s_flush;
    static void place(LayerShellQt::Window *layer);
};
