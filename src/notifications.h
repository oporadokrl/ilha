#pragma once

#include <QDBusAbstractAdaptor>
#include <QDBusConnection>
#include <QDBusServiceWatcher>
#include <QHash>
#include <QImage>
#include <QMutex>
#include <QObject>
#include <QQuickImageProvider>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include <memory>

// Pictures the notifications carry: raw pixels from the image-data hint, and
// icons from the theme by name. QML asks for image://ilha/data/<id> and
// image://ilha/theme/<name>. The engine owns each provider, so the pictures
// live in a store the provider and Notifications share.
struct NotificationImageStore {
    QMutex lock;
    QHash<uint, QImage> images;
};

class NotificationImages : public QQuickImageProvider {
public:
    explicit NotificationImages(std::shared_ptr<NotificationImageStore> store)
        : QQuickImageProvider(QQuickImageProvider::Image), m_store(std::move(store)) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requestedSize) override;

private:
    std::shared_ptr<NotificationImageStore> m_store;
};

// The desktop's notification daemon (org.freedesktop.Notifications). A new
// notification opens the island for a moment as a banner, then stays in the
// island's list until it is dismissed. Do Not Disturb keeps the banners away,
// except for critical ones.
//
// It honours Omarchy's own hints, as Omarchy's daemon does: omarchy-glyph for
// the icon, omarchy-exec-argv for what a click runs, and omarchy-actions for
// buttons that run commands. Those are argv arrays run without a shell, held
// to the same structural checks (see Security.js in Omarchy's daemon): any
// session-bus sender can set them, and they run as the user that sender
// already runs as.
class Notifications : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList list READ list NOTIFY changed)
    Q_PROPERTY(uint banner READ banner NOTIFY bannerChanged)
    Q_PROPERTY(bool doNotDisturb READ doNotDisturb WRITE setDoNotDisturb NOTIFY doNotDisturbChanged)
    Q_PROPERTY(bool serving READ serving NOTIFY servingChanged)

public:
    // A local picture as a file:// URL, or "" for anything else: no query,
    // no "..", and nothing under /proc, /sys, /dev or /run.
    static QString safeLocalImage(const QString &text);
    // stateDir keeps Do Not Disturb across restarts; empty means
    // ~/.local/state/ilha.
    explicit Notifications(const QString &stateDir = {}, QObject *parent = nullptr);

    enum CloseReason { Expired = 1, Dismissed = 2, Closed = 3 };

    QVariantList list() const;
    uint banner() const { return m_banner; }
    bool doNotDisturb() const { return m_dnd; }
    void setDoNotDisturb(bool on);
    bool serving() const { return m_serving; }
    // A provider for an engine, which takes ownership of it.
    NotificationImages *createImageProvider() const { return new NotificationImages(m_images); }

    // Takes the name on the session bus, and again whenever another daemon
    // lets go of it.
    void serve(QDBusConnection bus);

    // What Notify() does, without D-Bus. Returns the notification's id.
    uint notify(const QString &appName, uint replacesId, const QString &appIcon, const QString &summary,
                const QString &body, const QStringList &actions, const QVariantMap &hints, int expireTimeout);
    void close(uint id, CloseReason reason);

    // A click on it: its default action, its command, or else the window of
    // the app that sent it.
    Q_INVOKABLE void activate(uint id);
    // One of its buttons, by the index in its "buttons" list.
    Q_INVOKABLE void press(uint id, int button);
    Q_INVOKABLE void dismiss(uint id) { close(id, Dismissed); }
    Q_INVOKABLE void dismissAll();
    // The newest: a click when it has something to do, else dismissed.
    Q_INVOKABLE bool act();
    Q_INVOKABLE bool dismissNewest();
    // The banner leaves early, as when the pointer leaves it.
    Q_INVOKABLE void endBanner();

    // Plain text from the little markup the spec allows, with nothing loaded.
    static QString plainText(const QString &markup);
    // The structural checks on an omarchy-exec-argv hint; empty when refused.
    static QStringList execArgv(const QVariant &value);

signals:
    void changed();
    void bannerChanged();
    void doNotDisturbChanged();
    void servingChanged();
    // For D-Bus.
    void notificationClosed(uint id, uint reason);
    void actionInvoked(uint id, const QString &key);

private:
    struct Entry {
        uint id = 0;
        QString appName;
        QString summary;
        QString body;
        QString icon;   // an image:// or file:// source, or empty
        QString glyph;  // an icon-font glyph instead
        QStringList actionKeys, actionLabels;      // the sender's own buttons
        QList<QStringList> commandArgvs;           // or Omarchy's, which run commands
        QStringList commandLabels;
        QStringList clickArgv;
        QString desktopEntry;
        bool critical = false;
        bool sticky = false;
        bool transient = false;
        bool live = true; // false once closed towards its sender
        qint64 time = 0;
    };

    Entry *find(uint id);
    void showBanner(uint id, int timeout);
    void focusSender(const Entry &entry);
    void saveDoNotDisturb() const;
    QVariantMap describe(const Entry &entry) const;

    QList<Entry> m_entries; // newest first
    uint m_nextId = 1;
    uint m_banner = 0;
    QTimer m_bannerTimer;
    bool m_dnd = false;
    bool m_serving = false;
    QString m_stateDir;
    std::shared_ptr<NotificationImageStore> m_images;
    QDBusServiceWatcher m_watcher;
};

// The D-Bus face of Notifications, as the spec names it.
class NotificationsAdaptor : public QDBusAbstractAdaptor {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.freedesktop.Notifications")

public:
    explicit NotificationsAdaptor(Notifications *parent);

public slots:
    QStringList GetCapabilities();
    uint Notify(const QString &app_name, uint replaces_id, const QString &app_icon, const QString &summary,
                const QString &body, const QStringList &actions, const QVariantMap &hints, int expire_timeout);
    void CloseNotification(uint id);
    QString GetServerInformation(QString &vendor, QString &version, QString &spec_version);

signals:
    void NotificationClosed(uint id, uint reason);
    void ActionInvoked(uint id, const QString &action_key);

private:
    Notifications *m_notifications;
};
