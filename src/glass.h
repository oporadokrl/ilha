#pragma once

#include <QObject>
#include <QString>

class Settings;
class Theme;

// The blur behind the island's glass. Hyprland blurs a see-through surface
// only when asked, and blur is off in Omarchy unless a Glassy mode is on, so
// while the setting is on this asks it at runtime, through `hyprctl eval`,
// with Omarchy's own frosted glass and a layer rule for the island alone.
// Nothing is written to the user's config: a reload drops it, so it is asked
// again after every reload, and turning glass off reloads to undo it.
class Glass : public QObject {
    Q_OBJECT

public:
    // Tests pass a fake hyprctl; an empty one means Hyprland's, when it runs.
    Glass(Settings *settings, Theme *theme, const QString &hyprctl = {}, QObject *parent = nullptr);
    ~Glass() override;

    static QString rule();

private:
    void follow();
    void run(const QStringList &arguments);

    Settings *m_settings;
    QString m_hyprctl;
    bool m_applied = false;
};
