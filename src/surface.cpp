#include "surface.h"

#include <QGuiApplication>
#include <QRegion>
#include <QWindow>

#include <LayerShellQt/window.h>

void Surface::attach(QWindow *window) {
    if (QGuiApplication::platformName() != "wayland")
        return;
    auto *layer = LayerShellQt::Window::get(window);
    layer->setScope("ilha");
    layer->setLayer(LayerShellQt::Window::LayerTop);
    layer->setAnchors(LayerShellQt::Window::AnchorTop);
    // Over the middle of the bar, where the clock was: it ignores the bar's
    // exclusive zone and keeps none of its own.
    layer->setExclusiveZone(-1);
    layer->setMargins(QMargins(0, 2, 0, 0));
    // No keyboard until it is opened on purpose; see setKeyboard().
    layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityNone);
    layer->setActivateOnShow(false);
    layer->setWantsToBeOnActiveScreen(false);
}

void Surface::setInputRegion(QWindow *window, const QRectF &rect) {
    if (window)
        window->setMask(QRegion(rect.toAlignedRect()));
}

void Surface::setKeyboard(QWindow *window, bool on) {
    if (!window || QGuiApplication::platformName() != "wayland")
        return;
    LayerShellQt::Window::get(window)->setKeyboardInteractivity(
        on ? LayerShellQt::Window::KeyboardInteractivityOnDemand : LayerShellQt::Window::KeyboardInteractivityNone);
    if (on)
        window->requestActivate();
}
