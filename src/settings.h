#pragma once

#include <QObject>
#include <QString>

// The island's own choices, kept in ~/.config/ilha/settings.json and changed
// from its settings view.
class Settings : public QObject {
    Q_OBJECT
    // The battery's icon beside the time in the closed island.
    Q_PROPERTY(bool compactBattery READ compactBattery WRITE setCompactBattery NOTIFY changed)

public:
    // An empty directory means ~/.config/ilha.
    explicit Settings(const QString &directory = {}, QObject *parent = nullptr);

    bool compactBattery() const { return m_compactBattery; }
    void setCompactBattery(bool on);

signals:
    void changed();

private:
    void load();
    bool save() const;

    QString m_path;
    bool m_compactBattery = false;
};
