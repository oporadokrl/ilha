#include "glass.h"

#include "settings.h"
#include "theme.h"

#include <QProcess>
#include <QStandardPaths>

Glass::Glass(Settings *settings, Theme *theme, const QString &hyprctl, QObject *parent)
    : QObject(parent), m_settings(settings) {
    if (!hyprctl.isEmpty())
        m_hyprctl = hyprctl;
    else if (!qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE"))
        m_hyprctl = QStandardPaths::findExecutable("hyprctl");
    connect(settings, &Settings::changed, this, &Glass::follow);
    // A reload (a theme switch, the user's own edit) drops what was asked.
    connect(theme, &Theme::hyprlandReloaded, this, [this] {
        m_applied = false;
        follow();
    });
    follow();
}

Glass::~Glass() {
    // The blur goes with the island.
    if (m_applied && !m_hyprctl.isEmpty())
        QProcess::startDetached(m_hyprctl, {"reload"});
}

QString Glass::rule() {
    // Omarchy's frosted glass where it has it; a plain blur otherwise.
    return QStringLiteral(
        "if not pcall(function() require(\"default.hypr.glass\")() end) then "
        "hl.config({ decoration = { blur = { enabled = true, size = 6, passes = 3, vibrancy = 0.3 } } }) end; "
        "hl.layer_rule({ match = { namespace = \"^ilha$\" }, blur = true, ignore_alpha = 0.2 })");
}

void Glass::follow() {
    if (m_hyprctl.isEmpty())
        return;
    const bool on = m_settings->glass();
    if (on && !m_applied) {
        m_applied = true;
        run({"eval", rule()});
    } else if (!on && m_applied) {
        m_applied = false;
        run({"reload"});
    }
}

void Glass::run(const QStringList &arguments) {
    auto *process = new QProcess(this);
    connect(process, &QProcess::finished, process, &QObject::deleteLater);
    connect(process, &QProcess::errorOccurred, process, &QObject::deleteLater);
    process->start(m_hyprctl, arguments);
}
