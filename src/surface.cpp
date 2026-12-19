#include "surface.h"

#include <QGuiApplication>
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
            // Made again, it is the newest surface in its layer: on top.
            m_window->hide();
            m_window->show();
        }
    });
    // A socket that can't be reached or drops is tried again, less often each time.
    m_reconnect.setSingleShot(true);
    m_reconnect.setInterval(1000);
    connect(&m_events, &QLocalSocket::connected, this, [this] {
        m_reconnect.setInterval(1000);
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
