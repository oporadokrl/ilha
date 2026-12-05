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

public:
    // An empty directory means ~/.config/ilha.
    explicit Settings(const QString &directory = {}, QObject *parent = nullptr);

    bool compactBattery() const { return m_compactBattery; }
    void setCompactBattery(bool on);
    int alertSeconds() const { return m_alertSeconds; }
    void setAlertSeconds(int seconds);
    bool glass() const { return m_glass; }
    void setGlass(bool on);

signals:
    void changed();

private:
    void load();
    bool save() const;

    QString m_path;
    bool m_compactBattery = false;
    int m_alertSeconds = 10;
    bool m_glass = false;
};
