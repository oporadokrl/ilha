#include "surface.h"

#include <QGuiApplication>
#include <QScreen>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegion>
#include <QStandardPaths>
#include <QWindow>

#include <LayerShellQt/window.h>

void Surface::attach(QWindow *window) {
    if (QGuiApplication::platformName() != "wayland")
        return;
    auto *layer = LayerShellQt::Window::get(window);
    layer->setScope("ilha");
    layer->setLayer(LayerShellQt::Window::LayerTop);
    // Over the middle of the bar, where the clock was, or at the foot of the
    // screen: it ignores the bar's exclusive zone and keeps none of its own.
    layer->setExclusiveZone(-1);
    place(layer);
    // No keyboard until it is opened on purpose; see setKeyboard().
    layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityNone);
    layer->setActivateOnShow(false);
    layer->setWantsToBeOnActiveScreen(false);
}

bool Surface::covered(const QByteArray &layers, const QString &name) {
    // {"eDP-1": {"levels": {"2": [{"namespace": ...}, ...]}}}: level 2 is the
    // top layer, listed from the bottom up.
    const QJsonObject monitors = QJsonDocument::fromJson(layers).object();
    for (const QJsonValue &monitor : monitors) {
        const QJsonArray top = monitor.toObject().value("levels").toObject().value("2").toArray();
        bool mine = false;
        for (const QJsonValue &surface : top) {
            if (surface.toObject().value("namespace").toString() == name)
                mine = true;
            else if (mine)
                return true;
        }
    }
    return false;
}

void Surface::keepOnTop(QWindow *window) {
    if (!window || QGuiApplication::platformName() != "wayland"
        || qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE"))
        return;
    const QString hyprctl = QStandardPaths::findExecutable("hyprctl");
    if (hyprctl.isEmpty())
        return;
    m_window = window;
    const QString events = qEnvironmentVariable("XDG_RUNTIME_DIR") + "/hypr/"
                         + qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE") + "/.socket2.sock";

    // A shell starting opens its layers in a burst: look once they settle.
    m_settle.setSingleShot(true);
    m_settle.setInterval(400);
    connect(&m_events, &QLocalSocket::readyRead, this, [this] {
        while (m_events.canReadLine()) {
            const QByteArray line = m_events.readLine().trimmed();
            if (line.startsWith("openlayer>>") && line.mid(11) != "ilha")
                m_settle.start();
            else if (line.startsWith("focusedmon>>")) {
                // focusedmon>>NAME,WORKSPACE
                m_focused = QString::fromUtf8(line.mid(12).split(',').value(0));
                applyMonitor(m_window);
            }
        }
    });
    connect(&m_settle, &QTimer::timeout, this, [this, hyprctl] {
        if (m_layers.state() == QProcess::NotRunning)
            m_layers.start(hyprctl, {"layers", "-j"});
    });
    connect(&m_layers, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        if (code != 0 || status != QProcess::NormalExit || !m_window)
            return;
        if (covered(m_layers.readAllStandardOutput(), "ilha")) {
            // Made again, it is the newest surface in its layer: on top, and
            // on the screen it was put on, not the one the window falls back to.
            m_window->hide();
            if (!m_placed.isEmpty())
                for (QScreen *screen : QGuiApplication::screens())
                    if (screen->name() == m_placed)
                        m_window->setScreen(screen);
            m_window->show();
        }
    });
    // A socket that can't be reached or drops is tried again, less often each time.
    m_reconnect.setSingleShot(true);
    m_reconnect.setInterval(1000);
    connect(&m_monitors, &QProcess::finished, this, [this] {
        const QJsonArray monitors = QJsonDocument::fromJson(m_monitors.readAllStandardOutput()).array();
        for (const QJsonValue &monitor : monitors)
            if (monitor.toObject().value("focused").toBool())
                m_focused = monitor.toObject().value("name").toString();
        applyMonitor(m_window);
    });
    connect(&m_events, &QLocalSocket::connected, this, [this, hyprctl] {
        m_reconnect.setInterval(1000);
        if (m_monitors.state() == QProcess::NotRunning)
            m_monitors.start(hyprctl, {"monitors", "-j"});
        m_settle.start(); // something may have opened while it was away
    });
    connect(&m_events, &QLocalSocket::disconnected, &m_reconnect, qOverload<>(&QTimer::start));
    connect(&m_events, &QLocalSocket::errorOccurred, &m_reconnect, qOverload<>(&QTimer::start));
    connect(&m_reconnect, &QTimer::timeout, this, [this, events] {
        m_reconnect.setInterval(std::min(m_reconnect.interval() * 2, 60000));
        m_events.abort();
        m_events.connectToServer(events, QIODevice::ReadOnly);
    });
    m_events.connectToServer(events, QIODevice::ReadOnly);
}

QString Surface::s_monitor;
bool Surface::s_bottom = false;
bool Surface::s_flush = false;

void Surface::place(LayerShellQt::Window *layer) {
    layer->setAnchors(s_bottom ? LayerShellQt::Window::AnchorBottom : LayerShellQt::Window::AnchorTop);
    layer->setMargins(s_flush ? QMargins() : s_bottom ? QMargins(0, 0, 0, 4) : QMargins(0, 2, 0, 0));
}

void Surface::setBottom(QWindow *window, bool on) {
    if (on == s_bottom)
        return;
    s_bottom = on;
    if (window && QGuiApplication::platformName() == "wayland")
        place(LayerShellQt::Window::get(window));
}

void Surface::setFlush(QWindow *window, bool on) {
    if (on == s_flush)
        return;
    s_flush = on;
    if (window && QGuiApplication::platformName() == "wayland")
        place(LayerShellQt::Window::get(window));
}

QString Surface::pickScreen(const QString &monitor, const QString &focused, const QStringList &screens) {
    const QString wanted = monitor == "focused" ? focused : monitor;
    return !wanted.isEmpty() && screens.contains(wanted) ? wanted : QString();
}

void Surface::setMonitor(QWindow *window, const QString &monitor) {
    if (monitor == s_monitor)
        return;
    const bool wasDefault = s_monitor.isEmpty();
    s_monitor = monitor;
    // Back to the compositor's choice: where it would put a new one.
    if (monitor.isEmpty() && !wasDefault && window && QGuiApplication::platformName() == "wayland") {
        m_placed.clear();
        moveTo(window, QGuiApplication::primaryScreen()->name());
    }
    applyMonitor(window);
}

void Surface::applyMonitor(QWindow *window) {
    if (!window || QGuiApplication::platformName() != "wayland")
        return;
    // Not from under a hand: a question, the open island or a prompt stay where they are.
    // And not before it is on show: it is made again then, and the call comes with that.
    if (!window->isVisible() || window->property("busy").toBool())
        return;
    QStringList names;
    for (QScreen *screen : QGuiApplication::screens())
        names << screen->name();
    const QString name = pickScreen(s_monitor, m_focused, names);
    // Where it is by what was done: the window's own screen isn't kept up to date.
    if (name.isEmpty() || name == (m_placed.isEmpty() ? window->screen()->name() : m_placed))
        return;
    m_placed = name;
    moveTo(window, name);
}

// A layer surface stays on the output it was made for, whatever the window's
// screen says: it is made again, on the other one.
void Surface::moveTo(QWindow *window, const QString &name) {
    for (QScreen *screen : QGuiApplication::screens()) {
        if (screen->name() != name)
            continue;
        const bool shown = window->isVisible();
        if (shown)
            window->hide();
        window->setScreen(screen);
        if (shown)
            window->show();
        return;
    }
}

void Surface::setInputRegion(QWindow *window, const QRectF &rect) {
    if (window)
        window->setMask(QRegion(rect.toAlignedRect()));
}

void Surface::setKeyboard(QWindow *window, bool on, bool exclusive) {
    if (!window || QGuiApplication::platformName() != "wayland")
        return;
    LayerShellQt::Window::get(window)->setKeyboardInteractivity(
        !on ? LayerShellQt::Window::KeyboardInteractivityNone
        : exclusive ? LayerShellQt::Window::KeyboardInteractivityExclusive
                    : LayerShellQt::Window::KeyboardInteractivityOnDemand);
    if (on)
        window->requestActivate();
}
