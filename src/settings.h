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

public:
    // An empty directory means ~/.config/ilha.
    explicit Settings(const QString &directory = {}, QObject *parent = nullptr);

    bool compactBattery() const { return m_compactBattery; }
    void setCompactBattery(bool on);
    int alertSeconds() const { return m_alertSeconds; }
    void setAlertSeconds(int seconds);

signals:
    void changed();

private:
    void load();
    bool save() const;

    QString m_path;
    bool m_compactBattery = false;
    int m_alertSeconds = 10;
};
