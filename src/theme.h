#pragma once

#include <QColor>
#include <QFileSystemWatcher>
#include <QHash>
#include <QLocalSocket>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <QVariantMap>

// Follows the Omarchy theme live: its whole palette, whether it is light or
// dark, and Hyprland's window rounding as radius.
class Theme : public QObject {
    Q_OBJECT
    Q_PROPERTY(QColor accent READ accent NOTIFY changed)
    Q_PROPERTY(QColor accentForeground READ accentForeground NOTIFY changed)
    Q_PROPERTY(QColor background READ background NOTIFY changed)
    Q_PROPERTY(QColor foreground READ foreground NOTIFY changed)
    Q_PROPERTY(QVariantMap colors READ colors NOTIFY changed)
    Q_PROPERTY(bool light READ light NOTIFY changed)
    Q_PROPERTY(int radius READ radius NOTIFY changed)
    // The shell's own surfaces, as Omarchy's bar and notifications draw them,
    // from the theme's shell.toml and the user's ~/.config/omarchy/shell.toml:
    // surface, text and border (with borderWidth) of a notification, and the
    // fill and border of a control at rest (control…), under the pointer
    // (hover…) and chosen (selected…), each with its alpha applied.
    Q_PROPERTY(QVariantMap shell READ shell NOTIFY changed)

public:
    // Tests pass a temp directory, a fake hyprctl, and their own event socket.
    // The user's shell.toml is read from `userShell`, by default
    // ~/.config/omarchy/shell.toml.
    explicit Theme(const QString &currentDirectory = {}, QObject *parent = nullptr, const QString &hyprctl = {},
                   const QString &hyprlandEvents = {}, const QString &userShell = {});
    ~Theme() override;

    QColor accent() const { return color("accent"); }
    QColor accentForeground() const;
    QColor background() const { return color("background"); }
    QColor foreground() const { return color("foreground"); }
    QVariantMap colors() const;
    bool light() const { return m_light; }
    int radius() const { return m_radius; }
    QVariantMap shell() const { return m_shell; }

    // "section.key" to its raw value, for every value in a shell.toml.
    static QHash<QString, QString> readShell(const QString &path);

    struct Palette {
        QHash<QString, QColor> colors;
        bool light = false;
    };
    static Palette readThemeColors(const QString &path);

signals:
    void changed();
    // Hyprland read its config again, dropping whatever was set at runtime.
    void hyprlandReloaded();

private:
    QColor color(const QString &key) const;
    void reload();
    QVariantMap resolveShell(const QHash<QString, QString> &values) const;
    void refreshRounding();

    QString m_directory;
    QHash<QString, QColor> m_colors;
    bool m_light = false;
    QString m_userShell;
    QVariantMap m_shell;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
    QString m_hyprctl;
    int m_radius = 0;
    bool m_roundingAgain = false;
    QProcess m_roundingProcess;
    QTimer m_roundingTimeout;
    QLocalSocket m_events;
    QTimer m_reconnect;
};
