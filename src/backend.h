#pragma once

#include <QDateTime>
#include <QFileSystemWatcher>
#include <QHash>
#include <QLocalServer>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

// Runs the plugins and keeps what each one last said.
//
// A plugin is any executable in the plugins folder. It runs for as long as
// the island does, and prints one line on stdout whenever its status changes:
// a JSON object (text, icon, detail, progress, urgent, priority, color,
// timeout, flash, splash, always, switch, on, panel, marks, days, input, action), or plain text. An empty line or an empty text hides it.
// Clicking it writes "click" to its stdin. Nothing here polls: plugins wait
// on their own events, and the folder is watched for plugins coming and going.
//
// Other programs push a one-off status through the local socket
// (`ilha push <id> <json>`), which takes the same JSON.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList items READ items NOTIFY itemsChanged)
    Q_PROPERTY(QVariantMap featured READ featured NOTIFY itemsChanged)
    Q_PROPERTY(QString pluginDirectory READ pluginDirectory CONSTANT)
    // The plugin that asked for the whole island for a moment ("splash"): the
    // charger going in, say. Empty when none.
    Q_PROPERTY(QVariantMap splash READ splash NOTIFY splashChanged)
    // A question an agent put to the user (`ilha ask`), the oldest first: its
    // header, question, detail and options. Empty when none.
    Q_PROPERTY(QVariantMap asking READ asking NOTIFY askingChanged)

public:
    // An empty directory means ~/.config/ilha/plugins. When the folder doesn't
    // exist yet and seedExamples is set, it starts with the bundled examples.
    // Minimal (the settings' hidden island that comes down only for changes):
    // from the start, only the plugins that can show a change of status run.
    explicit Backend(const QString &pluginDirectory = {}, bool seedExamples = true, QObject *parent = nullptr,
                     bool minimal = false);
    ~Backend() override;

    QVariantList items() const;
    QVariantMap featured() const;
    QVariantMap splash() const;
    QVariantMap asking() const;
    // Whether questions are taken at all; off, each is sent back at once to
    // be answered where it was asked.
    void setAnswering(bool on) { m_answering = on; }
    // Chooses the option of the question shown, which goes back to whoever
    // asked. Below zero, or past the last: "none", to answer elsewhere.
    Q_INVOKABLE void answer(int index);
    // Answers with these words (what was typed, or the options chosen).
    Q_INVOKABLE void reply(const QString &text);
    QString pluginDirectory() const { return m_directory; }

    // Clicking a plugin: "click" on its stdin.
    Q_INVOKABLE void activate(const QString &id);
    // A row of its panel that asked for clicks.
    Q_INVOKABLE void activateRow(const QString &id, int row);
    // The field at the foot of its panel ("input"): "type TEXT" as it is
    // written, "enter TEXT" when it is sent.
    Q_INVOKABLE void type(const QString &id, const QString &text);
    Q_INVOKABLE void enter(const QString &id, const QString &text);
    // A row of a day's list under its month: "click YYYY-MM-DD N".
    Q_INVOKABLE void activateDayRow(const QString &id, const QString &day, int row);
    // A button of its card of controls.
    Q_INVOKABLE void control(const QString &id, int index);
    // A click on its card's time bar: "seek S", in whole seconds.
    Q_INVOKABLE void seek(const QString &id, int seconds);
    // The wheel over the closed island, one notch: "scroll up" or "scroll
    // down" to the plugin that asked for it ("scroll": true, shown or not)
    // with the highest priority. False when none asked.
    Q_INVOKABLE bool scroll(int notches);
    // Only the plugins that can show a change of status ("splash" is in
    // their file: the charger, a switch, the volume), or all of them again.
    // The others stop and leave the island; nothing else of theirs runs.
    void setMinimal(bool on);
    bool minimal() const { return m_minimal; }
    // Restarts every plugin, as after editing one.
    Q_INVOKABLE void reload();
    Q_INVOKABLE void openPluginDirectory() const;
    // A click or Escape ends a splash early.
    Q_INVOKABLE void endSplash();

    // A status from outside, through the socket or a test.
    void push(const QString &id, const QByteArray &line);
    // Answers `ilha push` and a second launch on this socket.
    bool listen(const QString &socketPath);

    static QString defaultSocketPath();

    // Answers the socket's other commands ("notify act", "dnd toggle"): the
    // reply goes back on the line.
    void setCommandHandler(std::function<QByteArray(const QByteArray &)> handler) { m_commands = std::move(handler); }

signals:
    void itemsChanged();
    void splashChanged();
    void askingChanged();
    // A key for the question on show: 0 gives it back, 1 and up the options.
    void answerKey(int number);
    // A second launch asks the running island to open.
    void showRequested();

private:
    struct Plugin {
        QString id;
        QString path; // empty for a pushed status
        QDateTime modified;
        QPointer<QProcess> process;
        QByteArray buffer;
        QByteArray errors;
        QVariantMap state;
        QString error; // "", "exited" or "start"
        QTimer *timeout = nullptr;
        QTimer *flash = nullptr;
        qint64 order = 0; // when it last asked to be seen, for ties
        qint64 stated = 0; // when its last status arrived, in ms since the epoch
        int clears = 0; // how many times it asked to empty its panel's field
        // How many lines of its were taken in the current second, and the
        // last of those past the limit, for a moment later (a plugin stuck in
        // a loop can't keep the island busy with it).
        qint64 window = 0;
        int taken = 0;
        QByteArray held;
        int lines = 0; // all of them, taken or not
        // What it wrote to its error output in the current second.
        qint64 errorWindow = 0;
        qint64 errorTaken = 0;
    };

    struct Ask {
        QPointer<QLocalSocket> client;
        QVariantMap look;
        QStringList labels;
    };
    void ask(QLocalSocket *client, const QString &id, const QByteArray &json);
    void releaseHeld();

    void scan();
    void start(Plugin &plugin);
    void stop(Plugin &plugin);
    void remove(const QString &id);
    void apply(Plugin &plugin, const QByteArray &line);
    void readOutput(const QString &id);
    void seed();
    QVariantMap describe(const Plugin &plugin) const;
    static QString windowOf(const Plugin &plugin);
    void focusWindow(const QString &address);
    bool visible(const Plugin &plugin) const;

    QString m_directory;
    bool m_minimal = false;
    QHash<QString, Plugin> m_plugins;
    QFileSystemWatcher m_watcher;
    QTimer m_rescan;
    QLocalServer m_server;
    qint64 m_counter = 0;
    QString m_splash;
    QList<Ask> m_asks;
    bool m_answering = true;
    // What the splash says in place of its plugin's own (an icon for the
    // charger coming out), while the tile keeps its own.
    QVariantMap m_splashLook;
    QTimer m_splashTimer;
    QTimer m_heldTimer;
    std::function<QByteArray(const QByteArray &)> m_commands;
};
