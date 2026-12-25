#include "settings.h"

#include <algorithm>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

Settings::Settings(const QString &directory, QObject *parent)
    : QObject(parent),
      m_path((directory.isEmpty()
                  ? QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/ilha"
                  : directory)
             + "/settings.json") {
    load();
}

void Settings::load() {
    QFile file(m_path);
    if (!file.open(QIODevice::ReadOnly))
        return;
    // A file that isn't JSON keeps the defaults rather than failing.
    const QJsonObject object = QJsonDocument::fromJson(file.read(64 * 1024)).object();
    m_compactBattery = object.value("compactBattery").toBool(false);
    m_glass = object.value("glass").toBool(false);
    m_notch = object.value("notch").toBool(false);
    m_voiceReview = object.value("voiceReview").toBool(false);
    m_answerHere = object.value("answerHere").toBool(true);
    m_disabled = object.value("disabled").toBool(false);
    m_notchColor = object.value("notchColor").toString();
    m_hidden = object.value("hidden").toBool(false);
    m_edgePressure = std::clamp(object.value("edgePressure").toInt(0), -1, 3000);
    m_edgePressureBefore = std::clamp(object.value("edgePressureBefore").toInt(0), 0, 3000);
    // An agent's id, as Omarchy names them; anything else is the favorite.
    m_bottom = object.value("position").toString() == "bottom";
    m_monitor = validMonitor(object.value("monitor").toString());
    m_voiceAgent = object.value("voiceAgent").toString();
    if (!QRegularExpression("^[a-z0-9-]{1,40}$").match(m_voiceAgent).hasMatch())
        m_voiceAgent.clear();
    m_iconSplash = object.value("iconSplash").toBool(false);
    m_accentBorder = object.value("accentBorder").toBool(false);
    m_animationTime = std::clamp(object.value("animationTime").toInt(100), 0, 300);
    m_alertSeconds = std::clamp(object.value("alertSeconds").toInt(10), 1, 600);
}

bool Settings::save() const {
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    // Whatever else is in the file stays.
    QJsonObject object;
    if (QFile file(m_path); file.open(QIODevice::ReadOnly))
        object = QJsonDocument::fromJson(file.read(64 * 1024)).object();
    object["compactBattery"] = m_compactBattery;
    object["glass"] = m_glass;
    object["notch"] = m_notch;
    object["voiceReview"] = m_voiceReview;
    object["answerHere"] = m_answerHere;
    object["disabled"] = m_disabled;
    object["notchColor"] = m_notchColor;
    object["hidden"] = m_hidden;
    object["edgePressure"] = m_edgePressure;
    object["edgePressureBefore"] = m_edgePressureBefore;
    object["voiceAgent"] = m_voiceAgent;
    object["monitor"] = m_monitor;
    object["position"] = m_bottom ? "bottom" : "top";
    object["iconSplash"] = m_iconSplash;
    object["accentBorder"] = m_accentBorder;
    object["animationTime"] = m_animationTime;
    object["alertSeconds"] = m_alertSeconds;
    QSaveFile file(m_path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    file.write(QJsonDocument(object).toJson());
    return file.commit();
}

void Settings::setCompactBattery(bool on) {
    if (on == m_compactBattery)
        return;
    m_compactBattery = on;
    if (!save())
        qWarning("ilha: couldn't save %s", qPrintable(m_path));
    emit changed();
}

void Settings::setNotchColor(const QString &color) {
    if (color == m_notchColor)
        return;
    m_notchColor = color;
    if (!save())
        qWarning("ilha: couldn't save %s", qPrintable(m_path));
    emit changed();
}

void Settings::setVoiceReview(bool on) {
    if (on == m_voiceReview)
        return;
    m_voiceReview = on;
    if (!save())
        qWarning("ilha: couldn't save %s", qPrintable(m_path));
    emit changed();
}

void Settings::setAnswerHere(bool on) {
    if (on == m_answerHere)
        return;
    m_answerHere = on;
    if (!save())
        qWarning("ilha: couldn't save %s", qPrintable(m_path));
    emit changed();
}

void Settings::setNotch(bool on) {
    if (on == m_notch)
        return;
    m_notch = on;
    if (!save())
        qWarning("ilha: couldn't save %s", qPrintable(m_path));
    emit changed();
}

void Settings::setGlass(bool on) {
    if (on == m_glass)
        return;
    m_glass = on;
    if (!save())
        qWarning("ilha: couldn't save %s", qPrintable(m_path));
    emit changed();
}

void Settings::setHidden(bool on) {
    if (on == m_hidden)
        return;
    m_hidden = on;
    if (!save())
        qWarning("ilha: couldn't save %s", qPrintable(m_path));
    emit changed();
}

void Settings::setEdgePressure(int milliseconds) {
    milliseconds = std::clamp(milliseconds, -1, 3000);
    if (milliseconds == m_edgePressure)
        return;
    if (m_edgePressure >= 0)
        m_edgePressureBefore = m_edgePressure;
    m_edgePressure = milliseconds;
    if (!save())
        qWarning("ilha: couldn't save %s", qPrintable(m_path));
    emit changed();
}

void Settings::setIconSplash(bool on) {
    if (on == m_iconSplash)
        return;
    m_iconSplash = on;
    if (!save())
        qWarning("ilha: couldn't save %s", qPrintable(m_path));
    emit changed();
}

void Settings::setAccentBorder(bool on) {
    if (on == m_accentBorder)
        return;
    m_accentBorder = on;
    if (!save())
        qWarning("ilha: couldn't save %s", qPrintable(m_path));
    emit changed();
}

void Settings::setAlertSeconds(int seconds) {
    seconds = std::clamp(seconds, 1, 600);
    if (seconds == m_alertSeconds)
        return;
    m_alertSeconds = seconds;
    if (!save())
        qWarning("ilha: couldn't save %s", qPrintable(m_path));
    emit changed();
}

void Settings::setAnimationTime(int percent) {
    percent = std::clamp(percent, 0, 300);
    if (percent == m_animationTime)
        return;
    m_animationTime = percent;
    if (!save())
        qWarning("ilha: couldn't save %s", qPrintable(m_path));
    emit changed();
}

void Settings::showAgain() {
    if (!m_hidden && m_edgePressure >= 0)
        return;
    m_hidden = false;
    if (m_edgePressure < 0)
        m_edgePressure = m_edgePressureBefore;
    if (!save())
        qWarning("ilha: couldn't save %s", qPrintable(m_path));
    emit changed();
}

// A screen's name as the compositor gives it (DP-1, eDP-1, HDMI-A-2), or "focused".
QString Settings::validMonitor(const QString &name) {
    return QRegularExpression("^[A-Za-z0-9._:-]{1,40}$").match(name).hasMatch() ? name : QString();
}

void Settings::setMonitor(const QString &name) {
    const QString valid = validMonitor(name);
    if (valid == m_monitor)
        return;
    m_monitor = valid;
    if (!save())
        qWarning("ilha: couldn't save %s", qPrintable(m_path));
    emit changed();
}

void Settings::setDisabled(bool on) {
    if (on == m_disabled)
        return;
    m_disabled = on;
    if (!save())
        qWarning("ilha: couldn't save %s", qPrintable(m_path));
    emit changed();
}

void Settings::setVoiceAgent(const QString &agent) {
    const QString id = QRegularExpression("^[a-z0-9-]{1,40}$").match(agent).hasMatch() ? agent : QString();
    if (id == m_voiceAgent)
        return;
    m_voiceAgent = id;
    if (!save())
        qWarning("ilha: couldn't save %s", qPrintable(m_path));
    emit changed();
}

void Settings::setBottom(bool on) {
    if (on == m_bottom)
        return;
    m_bottom = on;
    if (!save())
        qWarning("ilha: couldn't save %s", qPrintable(m_path));
    emit changed();
}
