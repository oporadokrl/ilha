#pragma once

#include <QObject>
#include <QString>

// The island's own choices, kept in ~/.config/ilha/settings.json and changed
// from its settings view.
class Settings : public QObject {
    Q_OBJECT
    // The battery's icon beside the time in the closed island.
    Q_PROPERTY(bool compactBattery READ compactBattery WRITE setCompactBattery NOTIFY changed)
    // How long an alert (a coding agent near its limit) stays beside the
    // time before it goes back to its tile. Plugins read it from the file.
    Q_PROPERTY(int alertSeconds READ alertSeconds WRITE setAlertSeconds NOTIFY changed)
    // Frosted glass: the island see-through, over a blur of what is behind it.
    Q_PROPERTY(bool glass READ glass WRITE setGlass NOTIFY changed)
    // Black and joined to the edge of the screen, as a Mac's notch.
    Q_PROPERTY(bool notch READ notch WRITE setNotch NOTIFY changed)
    Q_PROPERTY(bool voiceReview READ voiceReview WRITE setVoiceReview NOTIFY changed)
    // Turned off altogether: the island quits, and stays out until `ilha on`.
    Q_PROPERTY(bool disabled READ disabled WRITE setDisabled NOTIFY changed)
    Q_PROPERTY(bool answerHere READ answerHere WRITE setAnswerHere NOTIFY changed)
    // The notch's background: empty for black, or a pastel's name.
    Q_PROPERTY(QString notchColor READ notchColor WRITE setNotchColor NOTIFY changed)
    // Hidden: nothing at the top of the screen until something changes (the
    // charger, a switch, the volume) or the pointer reaches the top edge.
    Q_PROPERTY(bool hidden READ hidden WRITE setHidden NOTIFY changed)
    // Hidden, how long the pointer has to press on the top edge, in
    // milliseconds, before the island comes down: 0 at once, -1 never (it
    // comes down only for a change or a notification, or from a key binding).
    Q_PROPERTY(int edgePressure READ edgePressure WRITE setEdgePressure NOTIFY changed)
    // Hidden with the edge pressure at never: only changes of status and
    // notifications. Only the plugins that can show a change of status run,
    // and the island opened offers only to come back (showAgain).
    Q_PROPERTY(bool minimal READ minimal NOTIFY changed)
    // The coding agent what is said to the island (F9) goes to: "" for the
    // favorite (Omarchy's default agent), or one by its id ("codex").
    Q_PROPERTY(QString voiceAgent READ voiceAgent WRITE setVoiceAgent NOTIFY changed)
    // At the foot of the screen rather than the top: it grows up from there,
    // and hidden, waits below the bottom edge.
    Q_PROPERTY(bool bottom READ bottom WRITE setBottom NOTIFY changed)
    // "" the compositor's choice, "focused" the screen in focus, or a screen's name.
    Q_PROPERTY(QString monitor READ monitor WRITE setMonitor NOTIFY changed)
    // A change of status (the charger, a switch, the volume) as an icon
    // alone, big in a squarer island, inside a ring when it has a meter.
    Q_PROPERTY(bool iconSplash READ iconSplash WRITE setIconSplash NOTIFY changed)
    // The island's border in the theme's accent color, open or closed.
    Q_PROPERTY(bool accentBorder READ accentBorder WRITE setAccentBorder NOTIFY changed)
    // How long the island's animations take, in percent of their own time:
    // 100 as they are, 200 twice as slow, 0 none at all.
    Q_PROPERTY(int animationTime READ animationTime WRITE setAnimationTime NOTIFY changed)

public:
    // An empty directory means ~/.config/ilha.
    explicit Settings(const QString &directory = {}, QObject *parent = nullptr);

    bool compactBattery() const { return m_compactBattery; }
    void setCompactBattery(bool on);
    int alertSeconds() const { return m_alertSeconds; }
    void setAlertSeconds(int seconds);
    bool glass() const { return m_glass; }
    void setGlass(bool on);
    bool notch() const { return m_notch; }
    void setNotch(bool on);
    bool voiceReview() const { return m_voiceReview; }
    bool answerHere() const { return m_answerHere; }
    bool disabled() const { return m_disabled; }
    void setDisabled(bool on);
    void setVoiceReview(bool on);
    void setAnswerHere(bool on);
    QString notchColor() const { return m_notchColor; }
    void setNotchColor(const QString &color);
    bool hidden() const { return m_hidden; }
    void setHidden(bool on);
    int edgePressure() const { return m_edgePressure; }
    void setEdgePressure(int milliseconds);
    bool minimal() const { return m_hidden && m_edgePressure < 0; }
    QString voiceAgent() const { return m_voiceAgent; }
    QString monitor() const { return m_monitor; }
    void setMonitor(const QString &name);
    bool bottom() const { return m_bottom; }
    void setBottom(bool on);
    void setVoiceAgent(const QString &agent);
    static QString validMonitor(const QString &name);
    // Out of the minimal mode: the island in sight again, and the edge
    // pressure as it was before never was chosen.
    Q_INVOKABLE void showAgain();
    bool iconSplash() const { return m_iconSplash; }
    void setIconSplash(bool on);
    bool accentBorder() const { return m_accentBorder; }
    void setAccentBorder(bool on);
    int animationTime() const { return m_animationTime; }
    void setAnimationTime(int percent);

signals:
    void changed();

private:
    void load();
    bool save() const;

    QString m_path;
    bool m_compactBattery = false;
    int m_alertSeconds = 10;
    bool m_glass = false;
    bool m_notch = false;
    bool m_voiceReview = false;
    bool m_answerHere = true;
    bool m_disabled = false;
    QString m_notchColor;
    bool m_hidden = false;
    int m_edgePressure = 0;
    int m_edgePressureBefore = 0; // the last one that wasn't never
    QString m_voiceAgent;
    QString m_monitor;
    bool m_bottom = false;
    bool m_iconSplash = false;
    bool m_accentBorder = false;
    int m_animationTime = 100;
};
