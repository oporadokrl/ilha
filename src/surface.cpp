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
    // No exclusive zone of its own, and it keeps clear of the bar's.
    layer->setExclusiveZone(0);
    layer->setMargins(QMargins(0, 6, 0, 0));
    layer->setKeyboardInteractivity(LayerShellQt::Window::KeyboardInteractivityOnDemand);
    layer->setActivateOnShow(false);
    layer->setWantsToBeOnActiveScreen(false);
}

void Surface::setInputRegion(QWindow *window, const QRectF &rect) {
    if (window)
        window->setMask(QRegion(rect.toAlignedRect()));
}
