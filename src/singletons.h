#pragma once

// The app's objects, as Main.qml sees them: singletons of the Ilha module
// (Theme.accent, Settings.glass), so qmlcachegen knows their types and
// compiles the bindings that use them to C++. Each stands for an object the
// app made before loading Main.qml; set them with Qml::expose first.

#include <QJSEngine>
#include <QQmlEngine>
#include <QtQml/qqmlregistration.h>

#include "backend.h"
#include "notifications.h"
#include "settings.h"
#include "store.h"
#include "surface.h"
#include "theme.h"
#include "translator.h"
#include "voice.h"

namespace Qml {

// The one object behind a singleton, kept by the app, never by QML.
template <typename T>
T *instance(T *object, QJSEngine *engine) {
    Q_ASSERT(object);
    Q_ASSERT(engine->thread() == object->thread());
    QJSEngine::setObjectOwnership(object, QJSEngine::CppOwnership);
    return object;
}

} // namespace Qml

struct TranslatorSingleton {
    Q_GADGET
    QML_FOREIGN(Translator)
    QML_NAMED_ELEMENT(Translator)
    QML_SINGLETON
public:
    inline static Translator *object = nullptr;
    static Translator *create(QQmlEngine *, QJSEngine *engine) { return Qml::instance(object, engine); }
};

struct ThemeSingleton {
    Q_GADGET
    QML_FOREIGN(Theme)
    QML_NAMED_ELEMENT(Theme)
    QML_SINGLETON
public:
    inline static Theme *object = nullptr;
    static Theme *create(QQmlEngine *, QJSEngine *engine) { return Qml::instance(object, engine); }
};

struct BackendSingleton {
    Q_GADGET
    QML_FOREIGN(Backend)
    QML_NAMED_ELEMENT(Backend)
    QML_SINGLETON
public:
    inline static Backend *object = nullptr;
    static Backend *create(QQmlEngine *, QJSEngine *engine) { return Qml::instance(object, engine); }
};

struct SurfaceSingleton {
    Q_GADGET
    QML_FOREIGN(Surface)
    QML_NAMED_ELEMENT(Surface)
    QML_SINGLETON
public:
    inline static Surface *object = nullptr;
    static Surface *create(QQmlEngine *, QJSEngine *engine) { return Qml::instance(object, engine); }
};

struct NotificationsSingleton {
    Q_GADGET
    QML_FOREIGN(Notifications)
    QML_NAMED_ELEMENT(Notifications)
    QML_SINGLETON
public:
    inline static Notifications *object = nullptr;
    static Notifications *create(QQmlEngine *, QJSEngine *engine) { return Qml::instance(object, engine); }
};

struct SettingsSingleton {
    Q_GADGET
    QML_FOREIGN(Settings)
    QML_NAMED_ELEMENT(Settings)
    QML_SINGLETON
public:
    inline static Settings *object = nullptr;
    static Settings *create(QQmlEngine *, QJSEngine *engine) { return Qml::instance(object, engine); }
};

struct StoreSingleton {
    Q_GADGET
    QML_FOREIGN(Store)
    QML_NAMED_ELEMENT(Store)
    QML_SINGLETON
public:
    inline static Store *object = nullptr;
    static Store *create(QQmlEngine *, QJSEngine *engine) { return Qml::instance(object, engine); }
};

struct VoiceSingleton {
    Q_GADGET
    QML_FOREIGN(Voice)
    QML_NAMED_ELEMENT(Voice)
    QML_SINGLETON
public:
    inline static Voice *object = nullptr;
    static Voice *create(QQmlEngine *, QJSEngine *engine) { return Qml::instance(object, engine); }
};

namespace Qml {

struct Objects {
    Translator *translator;
    Theme *theme;
    Backend *backend;
    Surface *surface;
    Notifications *notifications;
    Settings *settings;
    Store *store;
    Voice *voice;
};

// Before Main.qml loads: these are the objects its singletons stand for.
inline void expose(const Objects &objects) {
    TranslatorSingleton::object = objects.translator;
    ThemeSingleton::object = objects.theme;
    BackendSingleton::object = objects.backend;
    SurfaceSingleton::object = objects.surface;
    NotificationsSingleton::object = objects.notifications;
    SettingsSingleton::object = objects.settings;
    StoreSingleton::object = objects.store;
    VoiceSingleton::object = objects.voice;
}

} // namespace Qml
