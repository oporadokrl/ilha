#include "backend.h"
#include "notifications.h"

#include <QRegularExpression>

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QStandardPaths>
#include <QUrl>

#include <algorithm>
#include <csignal>
#include <sys/prctl.h>
#include <unistd.h>

namespace {

// A flash without a length keeps the plugin in front this long.
constexpr int defaultFlashMs = 3000;

// The longest stderr kept from a plugin, for the line that says why it stopped.
constexpr int errorBytes = 4096;
// What a plugin may write to its error output in a second.
constexpr qint64 maxErrorBytesPerSecond = 1 << 20;

QString lastLine(const QByteArray &text) {
    const QList<QByteArray> lines = text.trimmed().split('\n');
    return lines.isEmpty() ? QString() : QString::fromUtf8(lines.last()).trimmed();
}

} // namespace

Backend::Backend(const QString &pluginDirectory, bool seedExamples, QObject *parent, bool minimal)
    : QObject(parent),
      m_directory(pluginDirectory.isEmpty()
                      ? QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/ilha/plugins"
                      : pluginDirectory),
      m_minimal(minimal) {
    if (seedExamples && !QFileInfo::exists(m_directory))
        seed();
    QDir().mkpath(m_directory);

    // A save often arrives as several changes (write, rename, chmod), so the
    // folder is read again once they have settled.
    m_rescan.setSingleShot(true);
    m_rescan.setInterval(150);
    m_splashTimer.setSingleShot(true);
    m_heldTimer.setSingleShot(true);
    m_heldTimer.setInterval(400);
    connect(&m_heldTimer, &QTimer::timeout, this, &Backend::releaseHeld);
    connect(&m_splashTimer, &QTimer::timeout, this, &Backend::endSplash);
    // What a splash shows follows its plugin, as it changes.
    connect(this, &Backend::itemsChanged, this, [this] {
        if (!m_splash.isEmpty())
            emit splashChanged();
    });
    connect(&m_rescan, &QTimer::timeout, this, &Backend::scan);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, &m_rescan, qOverload<>(&QTimer::start));
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, &m_rescan, qOverload<>(&QTimer::start));
    m_watcher.addPath(m_directory);

    connect(&m_server, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *client = m_server.nextPendingConnection()) {
            connect(client, &QLocalSocket::disconnected, client, &QObject::deleteLater);
            connect(client, &QLocalSocket::readyRead, this, [this, client] {
                // A line that never ends is nobody we want to hear.
                if (!client->canReadLine() && client->bytesAvailable() > (1 << 20)) {
                    client->abort();
                    return;
                }
                while (client->canReadLine()) {
                    const QByteArray line = client->readLine().trimmed();
                    if (line == "show") {
                        emit showRequested();
                    } else if (line.startsWith("push ")) {
                        const QByteArray rest = line.mid(5);
                        const qsizetype space = rest.indexOf(' ');
                        const QString id = QString::fromUtf8(space < 0 ? rest : rest.left(space));
                        if (!id.isEmpty())
                            push(id, space < 0 ? QByteArray() : rest.mid(space + 1));
                    } else if (line.startsWith("ask ")) {
                        const QByteArray rest = line.mid(4);
                        const qsizetype space = rest.indexOf(' ');
                        if (space > 0) {
                            ask(client, QString::fromUtf8(rest.left(space)), rest.mid(space + 1));
                        } else {
                            client->write("none\n");
                        }
                    } else if (line.startsWith("answer ")) {
                        // From a key bound in the compositor: the question on show.
                        const QByteArray how = line.mid(7).trimmed();
                        bool number = false;
                        const int key = how == "terminal" ? 0 : how.toInt(&number);
                        if (m_asks.isEmpty()) {
                            client->write("none\n");
                        } else if (how == "terminal" || (number && key >= 1 && key <= 9)) {
                            emit answerKey(key);
                            client->write("ok\n");
                        } else {
                            client->write("error: answer takes terminal or a number from 1 to 9\n");
                        }
                    } else if (m_commands) {
                        client->write(m_commands(line) + "\n");
                    }
                }
            });
        }
    });

    scan();
}

// A question from an agent: held until the user chooses, the connection open
// as the way back. A caller that goes away (killed, timed out) takes it down.
void Backend::ask(QLocalSocket *client, const QString &id, const QByteArray &json) {
    const QVariantMap given = QJsonDocument::fromJson(json).object().toVariantMap();
    Ask pending;
    pending.client = client;
    QVariantList options;
    for (const QVariant &entry : given.value("options").toList()) {
        const QVariantMap option = entry.toMap();
        const QString label = option.value("label").toString().simplified().left(60);
        if (label.isEmpty() || label == "none")
            continue;
        pending.labels << label;
        options << QVariantMap{{"label", label}, {"description", option.value("description").toString().simplified().left(120)}};
        if (options.size() == 6)
            break;
    }
    if (!m_answering || options.isEmpty() || m_asks.size() >= 16) {
        client->write("none\n");
        return;
    }
    pending.look = QVariantMap{{"id", id},
                               {"header", given.value("header").toString().simplified().left(30)},
                               {"question", given.value("question").toString().simplified().left(300)},
                               {"detail", given.value("detail").toString().simplified().left(40)},
                               // What is being asked about (a command, a file), as it is: lines kept.
                               {"body", given.value("body").toString().remove('\r').replace('\t', "  ").left(1200).trimmed()},
                               {"multi", given.value("multi").toBool()},
                               {"other", given.value("other").toBool()},
                               {"options", options}};
    m_asks << pending;
    connect(client, &QLocalSocket::disconnected, this, [this, client] {
        const qsizetype before = m_asks.size();
        m_asks.removeIf([client](const Ask &a) { return a.client == client || a.client.isNull(); });
        if (m_asks.size() != before)
            emit askingChanged();
    });
    emit askingChanged();
}

QVariantMap Backend::asking() const {
    return m_asks.isEmpty() ? QVariantMap() : m_asks.first().look;
}

// The way back: "answer TEXT", or "none" to be answered where it was asked.
void Backend::answer(int index) {
    if (m_asks.isEmpty())
        return;
    const Ask ask = m_asks.takeFirst();
    if (ask.client) {
        ask.client->write(index >= 0 && index < ask.labels.size() ? "answer " + ask.labels.at(index).toUtf8() + "\n"
                                                                   : QByteArray("none\n"));
        ask.client->flush();
        ask.client->disconnectFromServer();
    }
    emit askingChanged();
}

void Backend::reply(const QString &text) {
    const QString words = text.simplified().left(500);
    if (m_asks.isEmpty() || words.isEmpty())
        return;
    const Ask ask = m_asks.takeFirst();
    if (ask.client) {
        ask.client->write("answer " + words.toUtf8() + "\n");
        ask.client->flush();
        ask.client->disconnectFromServer();
    }
    emit askingChanged();
}

Backend::~Backend() {
    // The questions go with the island, and the sockets that asked them are
    // closed only after this body: no word of it to a list that is gone.
    for (const Ask &pending : m_asks)
        if (pending.client)
            pending.client->disconnect(this);
    m_asks.clear();
    QList<QPointer<QProcess>> stopping;
    for (Plugin &plugin : m_plugins) {
        stopping << plugin.process;
        stop(plugin);
    }
    // The event loop is over by now, so each is waited for here, briefly: a
    // killed process is gone within milliseconds.
    for (const QPointer<QProcess> &process : stopping)
        if (process)
            process->waitForFinished(500);
}

QString Backend::defaultSocketPath() {
    QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (runtime.isEmpty())
        runtime = QDir::tempPath();
    return runtime + "/ilha.sock";
}

bool Backend::listen(const QString &socketPath) {
    // Only reached once nobody answered on the socket, so a file left there
    // belongs to an island that is gone.
    QLocalServer::removeServer(socketPath);
    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    return m_server.listen(socketPath);
}

void Backend::seed() {
    QDir().mkpath(m_directory);
    const QDir examples(":/examples");
    for (const QString &name : examples.entryList(QDir::Files)) {
        const QString target = m_directory + "/" + name;
        if (QFile::copy(examples.filePath(name), target))
            QFile::setPermissions(target, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner | QFile::ReadGroup
                                              | QFile::ExeGroup | QFile::ReadOther | QFile::ExeOther);
    }
}

namespace {
// A plugin that can take the whole island for a change of status says
// "splash" somewhere in its file.
bool showsChanges(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) && file.read(1024 * 1024).contains("splash");
}
} // namespace

void Backend::setMinimal(bool on) {
    if (on == m_minimal)
        return;
    m_minimal = on;
    scan();
}

void Backend::scan() {
    // A folder deleted and made again needs watching again.
    if (!m_watcher.directories().contains(m_directory))
        m_watcher.addPath(m_directory);

    QSet<QString> present;
    const QFileInfoList entries =
        QDir(m_directory).entryInfoList(QDir::Files | QDir::Executable | QDir::NoDotAndDotDot, QDir::Name);
    for (const QFileInfo &info : entries) {
        // Editors leave backups beside the file they save.
        if (info.fileName().endsWith('~'))
            continue;
        // Minimal: one that can't show a change of status doesn't run (and
        // one running goes, below, as if it were gone from the folder).
        if (m_minimal && !showsChanges(info.filePath()))
            continue;
        const QString id = info.fileName();
        present << id;
        if (!m_watcher.files().contains(info.filePath()))
            m_watcher.addPath(info.filePath());

        auto existing = m_plugins.find(id);
        if (existing != m_plugins.end() && existing->path == info.filePath()
            && existing->modified == info.lastModified())
            continue;
        if (existing == m_plugins.end()) {
            existing = m_plugins.insert(id, Plugin());
            existing->id = id;
        } else {
            // Edited: it starts again from nothing.
            stop(*existing);
            existing->state.clear();
            existing->error.clear();
        }
        existing->path = info.filePath();
        existing->modified = info.lastModified();
        start(*existing);
    }

    const QStringList ids = m_plugins.keys();
    for (const QString &id : ids)
        if (!m_plugins[id].path.isEmpty() && !present.contains(id))
            remove(id);
    emit itemsChanged();
}

void Backend::start(Plugin &plugin) {
    plugin.buffer.clear();
    plugin.errors.clear();
    auto *process = new QProcess(this);
    plugin.process = process;
    process->setWorkingDirectory(m_directory);
    // Its own process group, so stopping it stops what it started too (a
    // `pactl subscribe` in a pipe), and it goes when the island dies.
    process->setChildProcessModifier([] {
        setpgid(0, 0);
        prctl(PR_SET_PDEATHSIG, SIGTERM);
    });

    const QString id = plugin.id;
    connect(process, &QProcess::readyReadStandardOutput, this, [this, id] { readOutput(id); });
    connect(process, &QProcess::readyReadStandardError, this, [this, id, process] {
        auto it = m_plugins.find(id);
        if (it == m_plugins.end() || it->process != process)
            return;
        const QByteArray chunk = process->readAllStandardError();
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now - it->errorWindow >= 1000) {
            it->errorWindow = now;
            it->errorTaken = 0;
        }
        it->errorTaken += chunk.size();
        // Only the tail is kept, but a plugin writing more than any log is, is
        // stopped rather than read at the speed it writes for as long as it runs.
        if (it->errorTaken > maxErrorBytesPerSecond) {
            stop(*it);
            it->error = "exited";
            it->errors = "It wrote more than " + QByteArray::number(maxErrorBytesPerSecond >> 20) + " MiB of errors in a second, and was stopped.";
            emit itemsChanged();
            return;
        }
        it->errors += chunk;
        if (it->errors.size() > errorBytes)
            it->errors = it->errors.right(errorBytes);
    });
    connect(process, &QProcess::errorOccurred, this, [this, id, process](QProcess::ProcessError error) {
        auto it = m_plugins.find(id);
        if (error != QProcess::FailedToStart || it == m_plugins.end() || it->process != process)
            return;
        it->error = "start";
        it->errors = process->errorString().toUtf8();
        emit itemsChanged();
    });
    connect(process, &QProcess::finished, this, [this, id, process](int code, QProcess::ExitStatus status) {
        auto it = m_plugins.find(id);
        if (it == m_plugins.end() || it->process != process)
            return;
        readOutput(id);
        it->errors += process->readAllStandardError();
        // A plugin that finishes cleanly keeps what it last said; one that
        // fails says so in the island rather than vanishing.
        if (status == QProcess::CrashExit || code != 0) {
            it->error = "exited";
            if (it->errors.trimmed().isEmpty())
                it->errors = QByteArray::number(code);
        }
        process->deleteLater();
        emit itemsChanged();
    });
    process->start(plugin.path, {});
}

void Backend::stop(Plugin &plugin) {
    if (plugin.process) {
        QProcess *process = plugin.process;
        plugin.process = nullptr;
        process->disconnect(this);
        if (process->state() == QProcess::NotRunning) {
            process->deleteLater();
        } else {
            // Freed once it has gone, so it is never destroyed still running.
            connect(process, &QProcess::finished, process, &QObject::deleteLater);
            ::kill(-pid_t(process->processId()), SIGTERM);
            process->kill();
        }
    }
    delete plugin.timeout;
    plugin.timeout = nullptr;
    delete plugin.flash;
    plugin.flash = nullptr;
    plugin.held = QByteArray();
}

void Backend::remove(const QString &id) {
    auto it = m_plugins.find(id);
    if (it == m_plugins.end())
        return;
    stop(*it);
    m_plugins.erase(it);
}

// Lines taken from one plugin in a second; past it, only the latest of what
// arrives is kept, and shown a moment later.
static constexpr int maxLinesPerSecond = 60;
// Lines in a second that are not a status but a loop gone wrong.
static constexpr int maxLinesBeforeStopping = 2000;
// A line that never ends.
static constexpr qsizetype maxPartialLine = 4 << 20;

void Backend::readOutput(const QString &id) {
    auto it = m_plugins.find(id);
    if (it == m_plugins.end() || !it->process)
        return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - it->window >= 1000) {
        it->window = now;
        it->taken = 0;
        it->lines = 0;
    }
    const QByteArray chunk = it->process->readAllStandardOutput();
    it->lines += int(chunk.count('\n'));
    // Past any use: stopped, and said so, rather than read at the speed it
    // writes for as long as it runs.
    if (it->lines > maxLinesBeforeStopping) {
        stop(*it);
        it->error = "exited";
        it->errors = "It wrote more than " + QByteArray::number(maxLinesBeforeStopping) + " lines in a second, and was stopped.";
        emit itemsChanged();
        return;
    }
    it->buffer += chunk;
    qsizetype position = 0, newline;
    bool changed = false;
    while ((newline = it->buffer.indexOf('\n', position)) >= 0) {
        if (it->taken >= maxLinesPerSecond) {
            // Too many: of all the rest, only the last whole line counts.
            const qsizetype last = it->buffer.lastIndexOf('\n');
            const qsizetype start = std::max(position, last > 0 ? it->buffer.lastIndexOf('\n', last - 1) + 1 : 0);
            it->held = it->buffer.mid(start, last - start);
            position = last + 1;
            m_heldTimer.start(int(std::max<qint64>(10, 1000 - (now - it->window) + 5)));
            break;
        }
        // Cut off once, below, not from the front for each line (which made a
        // chatty plugin cost the island more than it cost itself).
        apply(*it, it->buffer.mid(position, newline - position));
        ++it->taken;
        position = newline + 1;
        changed = true;
    }
    it->buffer.remove(0, position);
    if (it->buffer.size() > maxPartialLine)
        it->buffer.clear();
    if (changed)
        emit itemsChanged();
}

void Backend::releaseHeld() {
    bool changed = false;
    for (Plugin &plugin : m_plugins) {
        if (plugin.held.isNull())
            continue;
        const QByteArray line = plugin.held;
        plugin.held = QByteArray();
        apply(plugin, line);
        changed = true;
    }
    if (changed)
        emit itemsChanged();
}

void Backend::push(const QString &id, const QByteArray &line) {
    auto it = m_plugins.find(id);
    if (it == m_plugins.end()) {
        it = m_plugins.insert(id, Plugin());
        it->id = id;
    }
    apply(*it, line);
    // A pushed status with nothing left to show is forgotten.
    if (it->path.isEmpty() && !visible(*it))
        remove(id);
    emit itemsChanged();
}

void Backend::apply(Plugin &plugin, const QByteArray &line) {
    const QByteArray trimmed = line.trimmed();
    QVariantMap state;
    if (trimmed.startsWith('{')) {
        QJsonParseError error;
        const QJsonDocument document = QJsonDocument::fromJson(trimmed, &error);
        if (error.error == QJsonParseError::NoError && document.isObject())
            state = document.object().toVariantMap();
        else
            state["text"] = QString::fromUtf8(trimmed);
    } else if (!trimmed.isEmpty()) {
        state["text"] = QString::fromUtf8(trimmed);
    }
    plugin.state = state;
    plugin.stated = QDateTime::currentMSecsSinceEpoch();
    plugin.error.clear();

    delete plugin.timeout;
    plugin.timeout = nullptr;
    // A flash under way outlasts the lines that follow it (an agent's
    // records rewritten a second later): only a line that says "flash"
    // again, or one that hides the plugin, ends it.
    if (state.contains("flash") || !visible(plugin)) {
        delete plugin.flash;
        plugin.flash = nullptr;
    }

    // Its field asked to be emptied, as after what was sent was done.
    if (state.value("input").toMap().value("clear").toBool())
        ++plugin.clears;

    const QString id = plugin.id;
    if (const double seconds = state.value("timeout").toDouble(); seconds > 0 && visible(plugin)) {
        // Gone after a while, as a volume change is; until then it is in front.
        plugin.order = ++m_counter;
        plugin.timeout = new QTimer(this);
        plugin.timeout->setSingleShot(true);
        connect(plugin.timeout, &QTimer::timeout, this, [this, id] {
            auto it = m_plugins.find(id);
            if (it == m_plugins.end())
                return;
            it->state.clear();
            it->timeout->deleteLater();
            it->timeout = nullptr;
            if (it->path.isEmpty())
                remove(id);
            emit itemsChanged();
        });
        plugin.timeout->start(int(seconds * 1000));
    }
    // The whole island, for a few seconds (true), as many as it says (a
    // number), or as an object: its own icon, text, detail and color over
    // the plugin's, for "seconds".
    const QVariant splash = state.value("splash");
    const bool look = splash.typeId() == QMetaType::QVariantMap;
    if (splash.isValid() && (look || splash.toBool()) && visible(plugin)) {
        const QVariant time = look ? splash.toMap().value("seconds") : splash;
        const double seconds = time.typeId() == QMetaType::Bool || !time.isValid() ? 0 : std::clamp(time.toDouble(), 0.0, 15.0);
        m_splashLook.clear();
        if (look) {
            const QVariantMap given = splash.toMap();
            for (const char *key : {"icon", "text", "detail", "color"})
                if (given.contains(key))
                    m_splashLook[key] = given.value(key).toString().left(key == QStringLiteral("detail") ? 300 : 200);
        }
        m_splash = plugin.id;
        m_splashTimer.start(seconds > 0 ? int(seconds * 1000) : 4000);
        emit splashChanged();
    }
    const QVariant flash = state.value("flash");
    if (flash.isValid() && flash.toBool() && visible(plugin)) {
        // In front for a while, then back in its place.
        plugin.order = ++m_counter;
        plugin.flash = new QTimer(this);
        plugin.flash->setSingleShot(true);
        connect(plugin.flash, &QTimer::timeout, this, [this, id] {
            auto it = m_plugins.find(id);
            if (it == m_plugins.end() || !it->flash)
                return;
            it->flash->deleteLater();
            it->flash = nullptr;
            emit itemsChanged();
        });
        const double seconds = flash.typeId() == QMetaType::Bool ? 0 : flash.toDouble();
        plugin.flash->start(seconds > 0 ? int(seconds * 1000) : defaultFlashMs);
    }
}

bool Backend::visible(const Plugin &plugin) const {
    return !plugin.error.isEmpty() || !plugin.state.value("text").toString().isEmpty();
}

// Up to a dozen rows of icon, text and detail; a row without text is none.
static QVariantList rowsOf(const QVariant &value) {
    QVariantList rows;
    for (const QVariant &entry : value.toList()) {
        const QVariantMap row = entry.toMap();
        const QString text = row.value("text").toString().left(200);
        if (text.isEmpty())
            continue;
        rows << QVariantMap{{"text", text},
                            {"icon", row.value("icon").toString().left(8)},
                            {"detail", row.value("detail").toString().left(300)},
                            {"clickable", row.value("click").toBool()}};
        if (rows.size() == 12)
            break;
    }
    return rows;
}

// Buttons along a wide card under the switches, as a player's: up to five,
// each an icon and the words for its tooltip; one without an icon is none.
static QVariantList controlsOf(const QVariant &value) {
    QVariantList controls;
    for (const QVariant &entry : value.toList()) {
        const QVariantMap control = entry.toMap();
        const QString icon = control.value("icon").toString().left(8);
        if (icon.isEmpty())
            continue;
        controls << QVariantMap{{"icon", icon}, {"text", control.value("text").toString().left(40)}};
        if (controls.size() == 5)
            break;
    }
    return controls;
}

// What opens when its tile is clicked: a month ("month", with the days that
// have something marked, and rows under it from "rows"), or the rows alone.
// Anything else is no panel, and a click goes straight to the plugin.
static QVariantMap panelOf(const QVariantMap &state) {
    const QVariant panel = state.value("panel");
    if (panel.typeId() == QMetaType::QString && panel.toString() == "month") {
        QStringList marks;
        static const QRegularExpression day("^\\d{4}-\\d{2}-\\d{2}$");
        for (const QVariant &mark : state.value("marks").toList())
            if (day.match(mark.toString()).hasMatch() && marks.size() < 400)
                marks << mark.toString();
        // A day's own rows, shown under the month while that day is chosen.
        QVariantMap days;
        const QVariantMap given = state.value("days").toMap();
        for (auto it = given.cbegin(); it != given.cend() && days.size() < 400; ++it)
            if (day.match(it.key()).hasMatch())
                days.insert(it.key(), rowsOf(it.value()));
        return {{"kind", "month"}, {"marks", marks}, {"rows", rowsOf(state.value("rows"))}, {"days", days}};
    }
    if (panel.typeId() != QMetaType::QVariantList)
        return {};
    const QVariantList rows = rowsOf(panel);
    if (rows.isEmpty())
        return {};
    return {{"kind", "rows"}, {"rows", rows}};
}

QVariantMap Backend::describe(const Plugin &plugin) const {
    QVariantMap item;
    item["id"] = plugin.id;
    // "battery.sh" shows as "battery".
    const qsizetype dot = plugin.id.lastIndexOf('.');
    item["name"] = dot > 0 ? plugin.id.left(dot) : plugin.id;
    item["text"] = plugin.state.value("text").toString();
    item["icon"] = plugin.state.value("icon").toString();
    item["detail"] = plugin.state.value("detail").toString();
    item["color"] = plugin.state.value("color").toString();
    item["urgent"] = plugin.state.value("urgent").toBool();
    // Always in the small island as text, not just an icon: the clock.
    item["always"] = plugin.state.value("always").toBool();
    // A switch: a small round button under the tiles, lit while it is on.
    item["switch"] = plugin.state.value("switch").toBool();
    item["on"] = plugin.state.value("on").toBool();
    // Clicking it closes the island first: for what happens on the screen
    // under it, such as picking a region to record.
    item["close"] = plugin.state.value("close").toBool();
    item["priority"] = plugin.state.value("priority").toInt();
    // It just asked to be seen: a flash, or a status that times out.
    item["fresh"] = plugin.flash != nullptr || plugin.timeout != nullptr;
    item["panel"] = panelOf(plugin.state);
    item["controls"] = controlsOf(plugin.state.value("controls"));
    // A picture of its own, a song's cover: a local file only.
    item["image"] = Notifications::safeLocalImage(plugin.state.value("image").toString());
    // Where it is in something that runs (a song), and how long that is: the
    // island counts on from "elapsed" while "running", from when it arrived.
    const double duration = plugin.state.value("duration").toDouble();
    item["duration"] = duration > 0 && duration < 1e7 ? duration : 0.0;
    item["elapsed"] = std::clamp(plugin.state.value("elapsed").toDouble(), 0.0, 1e7);
    item["running"] = plugin.state.value("running").toBool();
    item["stated"] = double(plugin.stated);
    // A field at the foot of its panel: its hint, and a note under it (what
    // the plugin made of the text, or how sending it went, red for an error).
    // A plain string is the hint alone.
    const QVariant input = plugin.state.value("input");
    if (input.typeId() == QMetaType::QString && !input.toString().isEmpty()) {
        item["input"] = QVariantMap{{"hint", input.toString().left(100)}, {"note", QString()}, {"error", false},
                                    {"clears", plugin.clears}};
    } else if (input.typeId() == QMetaType::QVariantMap) {
        const QVariantMap given = input.toMap();
        item["input"] = QVariantMap{{"hint", given.value("hint").toString().left(100)},
                                    {"note", given.value("note").toString().left(200)},
                                    {"error", given.value("error").toBool()},
                                    {"clears", plugin.clears}};
    } else {
        item["input"] = QVariantMap();
    }
    // The button at the foot of its panel that clicks the plugin itself.
    item["action"] = plugin.state.value("action").toString().left(40);
    const QVariant progress = plugin.state.value("progress");
    item["progress"] = progress.isValid() ? std::clamp(progress.toDouble(), 0.0, 1.0) : -1.0;
    item["error"] = plugin.error;
    item["errorDetail"] = plugin.error.isEmpty() ? QString() : lastLine(plugin.errors);
    item["window"] = windowOf(plugin);
    item["clickable"] = !windowOf(plugin).isEmpty() || (plugin.process && plugin.process->state() == QProcess::Running);
    return item;
}

QVariantList Backend::items() const {
    QList<const Plugin *> shown;
    for (const Plugin &plugin : m_plugins)
        if (visible(plugin))
            shown << &plugin;
    // What matters most first, and otherwise a steady order, so rows don't
    // move under the pointer when a plugin flashes.
    std::sort(shown.begin(), shown.end(), [](const Plugin *a, const Plugin *b) {
        const bool aUrgent = a->state.value("urgent").toBool() || !a->error.isEmpty();
        const bool bUrgent = b->state.value("urgent").toBool() || !b->error.isEmpty();
        if (aUrgent != bUrgent)
            return aUrgent;
        const int aPriority = a->state.value("priority").toInt(), bPriority = b->state.value("priority").toInt();
        if (aPriority != bPriority)
            return aPriority > bPriority;
        return a->id < b->id;
    });
    QVariantList list;
    for (const Plugin *plugin : shown)
        list << describe(*plugin);
    return list;
}

QVariantMap Backend::featured() const {
    // Urgent first, then whatever just asked to be seen (a flash, a status
    // with a timeout), the latest of those first, then by priority.
    const Plugin *best = nullptr;
    auto rank = [](const Plugin *p) {
        const bool urgent = p->state.value("urgent").toBool() || !p->error.isEmpty();
        const bool fresh = p->flash || p->timeout;
        return std::make_tuple(urgent, fresh, fresh ? p->order : 0, p->state.value("priority").toInt());
    };
    for (const Plugin &plugin : m_plugins) {
        if (!visible(plugin) || plugin.state.value("switch").toBool())
            continue;
        if (!best || rank(&plugin) > rank(best) || (rank(&plugin) == rank(best) && plugin.id < best->id))
            best = &plugin;
    }
    return best ? describe(*best) : QVariantMap();
}

QVariantMap Backend::splash() const {
    const auto it = m_plugins.constFind(m_splash);
    if (m_splash.isEmpty() || it == m_plugins.constEnd() || !visible(*it))
        return {};
    QVariantMap item = describe(*it);
    for (auto look = m_splashLook.cbegin(); look != m_splashLook.cend(); ++look)
        item[look.key()] = look.value();
    return item;
}

void Backend::endSplash() {
    if (m_splash.isEmpty())
        return;
    m_splash.clear();
    m_splashTimer.stop();
    emit splashChanged();
}

QString Backend::windowOf(const Plugin &plugin) {
    static const QRegularExpression address("^0x[0-9a-f]{1,16}$");
    const QString window = plugin.state.value("window").toString();
    return address.match(window).hasMatch() ? window : QString();
}

// Hyprland's window of that address takes the focus. Omarchy's Hyprland is
// asked in Lua; a plain one, its own way.
void Backend::focusWindow(const QString &address) {
    auto *hyprctl = new QProcess(this);
    connect(hyprctl, &QProcess::finished, this, [hyprctl, address] {
        if (!hyprctl->readAllStandardOutput().startsWith("ok"))
            QProcess::startDetached("hyprctl", {"dispatch", "focuswindow", "address:" + address});
        hyprctl->deleteLater();
    });
    hyprctl->start("hyprctl", {"dispatch", "hl.dsp.focus({ window = \"address:" + address + "\" })"});
}

void Backend::activate(const QString &id) {
    auto it = m_plugins.find(id);
    if (it == m_plugins.end())
        return;
    if (const QString window = windowOf(*it); !window.isEmpty()) {
        focusWindow(window);
        return;
    }
    if (!it->process || it->process->state() != QProcess::Running)
        return;
    it->process->write("click\n");
}

void Backend::activateRow(const QString &id, int row) {
    auto it = m_plugins.find(id);
    if (row < 0 || it == m_plugins.end() || !it->process || it->process->state() != QProcess::Running)
        return;
    // "click 2": the third row of its panel.
    it->process->write("click " + QByteArray::number(row) + "\n");
}

// One line, whatever was pasted, and not too long.
static QByteArray oneLine(const QString &text) {
    QString line = text.left(300);
    for (QChar &c : line)
        if (c.category() == QChar::Other_Control || c == QChar::LineSeparator || c == QChar::ParagraphSeparator)
            c = ' ';
    return line.trimmed().toUtf8();
}

void Backend::type(const QString &id, const QString &text) {
    auto it = m_plugins.find(id);
    if (it == m_plugins.end() || !it->process || it->process->state() != QProcess::Running)
        return;
    it->process->write("type " + oneLine(text) + "\n");
}

void Backend::enter(const QString &id, const QString &text) {
    auto it = m_plugins.find(id);
    const QByteArray line = oneLine(text);
    if (line.isEmpty() || it == m_plugins.end() || !it->process || it->process->state() != QProcess::Running)
        return;
    it->process->write("enter " + line + "\n");
}

void Backend::activateDayRow(const QString &id, const QString &day, int row) {
    static const QRegularExpression date("^\\d{4}-\\d{2}-\\d{2}$");
    auto it = m_plugins.find(id);
    if (row < 0 || !date.match(day).hasMatch() || it == m_plugins.end() || !it->process
        || it->process->state() != QProcess::Running)
        return;
    // "click 2026-12-11 0": the first row of that day.
    it->process->write("click " + day.toLatin1() + " " + QByteArray::number(row) + "\n");
}

void Backend::control(const QString &id, int index) {
    auto it = m_plugins.find(id);
    if (index < 0 || it == m_plugins.end() || !it->process || it->process->state() != QProcess::Running)
        return;
    // "control 1": the second button of its card.
    it->process->write("control " + QByteArray::number(index) + "\n");
}

void Backend::seek(const QString &id, int seconds) {
    auto it = m_plugins.find(id);
    if (seconds < 0 || it == m_plugins.end() || !it->process || it->process->state() != QProcess::Running)
        return;
    it->process->write("seek " + QByteArray::number(seconds) + "\n");
}

bool Backend::scroll(int notches) {
    Plugin *target = nullptr;
    for (Plugin &plugin : m_plugins) {
        if (!plugin.state.value("scroll").toBool() || !plugin.process || plugin.process->state() != QProcess::Running)
            continue;
        const int priority = plugin.state.value("priority").toInt();
        if (!target || priority > target->state.value("priority").toInt()
            || (priority == target->state.value("priority").toInt() && plugin.id < target->id))
            target = &plugin;
    }
    if (!target || notches == 0)
        return target != nullptr;
    const QByteArray line = notches > 0 ? "scroll up\n" : "scroll down\n";
    for (int i = 0; i < std::min(std::abs(notches), 10); ++i)
        target->process->write(line);
    return true;
}

void Backend::reload() {
    for (Plugin &plugin : m_plugins) {
        if (plugin.path.isEmpty())
            continue;
        stop(plugin);
        plugin.state.clear();
        plugin.error.clear();
        plugin.modified = {};
    }
    scan();
}

void Backend::openPluginDirectory() const {
    QDesktopServices::openUrl(QUrl::fromLocalFile(m_directory));
}
