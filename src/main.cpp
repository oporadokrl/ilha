#include <algorithm>
#include <memory>
// ilha — a dynamic island for the Omarchy desktop: a capsule at the top of
// the screen showing the status of the plugins added to it.

#include <QGuiApplication>
#include <QDBusConnection>
#include <QIcon>
#include <QLocalSocket>
#include <QKeySequence>
#include <QQmlApplicationEngine>
#include <QQmlExtensionPlugin>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSocketNotifier>
#include <QTimer>
#include <QUrl>

#include "backend.h"
#include "notifications.h"
#include "glass.h"
#include "settings.h"
#include "singletons.h"
#include "store.h"
#include "surface.h"
#include "theme.h"
#include "translator.h"

#include <csignal>

// Main.qml's module, linked into the app.
Q_IMPORT_QML_PLUGIN(IlhaPlugin)
#include <sys/socket.h>
#include <unistd.h>

namespace {

const char *usage = R"(Usage: ilha [command]

  ilha                    Show the island, or open the running one (nothing while off)
  ilha <on|off>           Turn the island on (and show it), or off altogether: it
                          quits and stays out, notifications included, until on
  ilha push <id> [json]   Show a status from outside a plugin; without json, clear it
  ilha notify <act|dismiss|dismiss-all|show|toggle>
                          Click or dismiss the newest notification, dismiss them all,
                          or open (or open and close) the island
  ilha dnd [on|off|toggle|status]
                          Do Not Disturb: banners stay away, except critical ones
  ilha voice <toggle|start|stop|type|cancel>
                          Speak a prompt to the coding agent, or write it (type)
  ilha answer <1-9|terminal>
                          Answer the question on show: the numbered option, or give it
                          back to the terminal (bind it to keys; exit 1: none on show).
  ilha ask <id> <json>    Put a question to the user in the island and print the option
                          chosen ({"question", "header", "options": [{"label"}]}); fails
                          when none is, to be asked elsewhere
  ilha --help             Show this help
  ilha --version          Show the version

Plugins are executables in ~/.config/ilha/plugins. Each prints a line of JSON
whenever its status changes: {"text": "...", "icon": "...", "detail": "...",
"progress": 0.5, "urgent": true, "priority": 1, "timeout": 2, "flash": true}.
)";

// Hands a line to the running island. False when there is none. With a
// reply wanted, waits for the line it answers with.
bool tell(const QByteArray &line, QByteArray *reply = nullptr) {
    QLocalSocket socket;
    socket.connectToServer(Backend::defaultSocketPath());
    if (!socket.waitForConnected(500))
        return false;
    socket.write(line + "\n");
    if (!socket.waitForBytesWritten(1000))
        return false;
    if (reply) {
        while (!socket.canReadLine() && socket.waitForReadyRead(2000)) {
        }
        *reply = socket.readLine().trimmed();
    }
    return true;
}

// The socket's commands, as the running island answers them.
QByteArray answer(Notifications &notifications, Voice &voice, const QByteArray &line, QObject *window) {
    if (line.startsWith("voice ")) {
        const QByteArray how = line.mid(6).trimmed();
        if (how == "toggle")
            voice.toggle();
        else if (how == "start")
            voice.start();
        else if (how == "stop")
            voice.finish();
        else if (how == "type")
            voice.type();
        else if (how == "cancel")
            voice.cancel();
        else
            return "error: voice takes toggle, start, stop, type or cancel";
        return "ok";
    }
    if (line == "notify act")
        return notifications.act() ? "ok" : "none";
    if (line == "notify dismiss")
        return notifications.dismissNewest() ? "ok" : "none";
    if (line == "notify dismiss-all") {
        notifications.dismissAll();
        return "ok";
    }
    if (line == "notify show" || line == "notify toggle") {
        if (window)
            QMetaObject::invokeMethod(window, line == "notify show" ? "expand" : "toggle");
        return "ok";
    }
    if (line.startsWith("dnd")) {
        const QByteArray how = line.mid(4).trimmed();
        if (how == "on")
            notifications.setDoNotDisturb(true);
        else if (how == "off")
            notifications.setDoNotDisturb(false);
        else if (how == "toggle" || how.isEmpty())
            notifications.setDoNotDisturb(!notifications.doNotDisturb());
        else if (how != "status")
            return "error: dnd takes on, off, toggle or status";
        return notifications.doNotDisturb() ? "on" : "off";
    }
    return "error: unknown command";
}

// A signal only writes a byte here; the event loop reads it and quits.
int signalPipe[2];

void onSignal(int) {
    const char byte = 1;
    [[maybe_unused]] auto written = ::write(signalPipe[0], &byte, 1);
}

// Logging out or `kill` ends the island through the event loop, so the
// plugins and everything they started are stopped with it, not left behind.
void quitOnSignals(QCoreApplication &app) {
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, signalPipe) != 0)
        return;
    auto *notifier = new QSocketNotifier(signalPipe[1], QSocketNotifier::Read, &app);
    QObject::connect(notifier, &QSocketNotifier::activated, &app, [] {
        char byte;
        [[maybe_unused]] auto read = ::read(signalPipe[1], &byte, 1);
        QCoreApplication::quit();
    });
    struct sigaction action = {};
    action.sa_handler = onSignal;
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_RESTART;
    for (int signal : {SIGTERM, SIGINT, SIGHUP})
        sigaction(signal, &action, nullptr);
}

} // namespace

int main(int argc, char *argv[]) {
    const QString command = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString();
    if (command == "--help" || command == "-h") {
        fputs(usage, stdout);
        return 0;
    }
    if (command == "--version") {
        puts("ilha 0.1.0");
        return 0;
    }
    if (command == "off") {
        QCoreApplication core(argc, argv);
        // The running island writes it down and quits; with none, it is written here.
        QByteArray reply;
        if (tell("off", &reply) && reply == "ok")
            return 0;
        Settings settings;
        settings.setDisabled(true);
        return Settings().disabled() ? 0 : 1;
    }
    if (command == "push") {
        // No window, so no display needed: scripts and agents call this.
        QCoreApplication core(argc, argv);
        if (argc < 3 || argc > 4 || QByteArray(argv[2]).isEmpty() || QByteArray(argv[2]).contains(' ')) {
            fputs("usage: ilha push <id> [json]\n", stderr);
            return 1;
        }
        QByteArray json = argc == 4 ? QByteArray(argv[3]).replace('\n', ' ') : QByteArray();
        if (!tell("push " + QByteArray(argv[2]) + " " + json)) {
            fputs("ilha: the island isn't running\n", stderr);
            return 1;
        }
        return 0;
    }
    if (command == "ask") {
        QCoreApplication core(argc, argv);
        if (argc != 4 || QByteArray(argv[2]).isEmpty() || QByteArray(argv[2]).contains(' ')) {
            fputs("usage: ilha ask <id> <json>\n", stderr);
            return 2;
        }
        QLocalSocket socket;
        socket.connectToServer(Backend::defaultSocketPath());
        if (!socket.waitForConnected(500))
            return 2;
        socket.write("ask " + QByteArray(argv[2]) + " " + QByteArray(argv[3]).replace('\n', ' ') + "\n");
        if (!socket.waitForBytesWritten(1000))
            return 2;
        // As long as it takes, but not past whoever asked: if the caller is
        // gone (it was killed), so is the question.
        const pid_t caller = getppid();
        while (!socket.canReadLine() && socket.state() == QLocalSocket::ConnectedState) {
            socket.waitForReadyRead(500);
            if (getppid() != caller)
                return 2;
        }
        const QByteArray reply = socket.readLine().trimmed();
        if (!reply.startsWith("answer "))
            return 1;
        puts(reply.mid(7).constData());
        return 0;
    }
    if (command == "notify" || command == "dnd" || command == "voice" || command == "answer") {
        QCoreApplication core(argc, argv);
        QByteArray line = command.toUtf8();
        for (int i = 2; i < argc; ++i)
            line += " " + QByteArray(argv[i]);
        if (command == "voice" && argc != 3) {
            fputs("usage: ilha voice <toggle|start|stop|type|cancel>\n", stderr);
            return 1;
        }
        if (command == "answer" && argc != 3) {
            fputs("usage: ilha answer <1-9|terminal>\n", stderr);
            return 1;
        }
        if (command == "notify" && argc != 3) {
            fputs("usage: ilha notify <act|dismiss|dismiss-all|show|toggle>\n", stderr);
            return 1;
        }
        QByteArray reply;
        if (!tell(line, &reply)) {
            fputs("ilha: the island isn't running\n", stderr);
            return 1;
        }
        if (reply.startsWith("error: ")) {
            fprintf(stderr, "ilha: %s\n", reply.mid(7).constData());
            return 1;
        }
        if (command == "dnd")
            puts(reply.constData());
        return reply == "none" ? 1 : 0;
    }
    if (!command.isEmpty() && command != "on") {
        fprintf(stderr, "ilha: unknown command \"%s\"\n%s", argv[1], usage);
        return 1;
    }

    QQuickWindow::setDefaultAlphaBuffer(true);
    QGuiApplication app(argc, argv);
    app.setApplicationName("ilha");
    app.setApplicationVersion("0.1.0");

    // Matches the window to ilha.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon. The compiled-in copy covers
    // a run from build/, and needs qt6-svg's icon engine.
    app.setDesktopFileName("ilha");
    app.setWindowIcon(QIcon::fromTheme("ilha", QIcon(":/ilha.svg")));

    QQuickStyle::setStyle("Material");

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    // One island: launching it again opens the running one.
    const bool looking = qEnvironmentVariableIsSet("OMARCHY_LOOK_SCREENSHOT");
    if (!looking && tell("show"))
        return 0;

    Settings settings;
    // Off: the launcher and the D-Bus activation get nothing until `ilha on`.
    if (command == "on")
        settings.setDisabled(false);
    else if (settings.disabled() && !looking)
        return 0;
    Theme theme;
    // Minimal from the start, the plugins it leaves out never start.
    Backend backend(qEnvironmentVariable("ILHA_PLUGINS"), true, nullptr, settings.minimal());
    QObject::connect(&settings, &Settings::changed, &backend, [&] { backend.setMinimal(settings.minimal()); });
    // A look listens too when asked (OMARCHY_LOOK_LISTEN), to be shown a question.
    if ((!looking || qEnvironmentVariableIsSet("OMARCHY_LOOK_LISTEN")) && !backend.listen(Backend::defaultSocketPath()))
        qWarning("ilha: can't listen on %s; `ilha push` won't reach this island",
                 qPrintable(Backend::defaultSocketPath()));
    Surface surface;
    quitOnSignals(app);

    // The desktop's notification daemon, once the name on the bus is free.
    Notifications notifications;
    // A look at the window offscreen leaves the real Hyprland alone.
    std::unique_ptr<Glass> glass;
    if (!looking)
        glass = std::make_unique<Glass>(&settings, &theme);
    if (!looking)
        notifications.serve(QDBusConnection::sessionBus());

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    Store store(backend.pluginDirectory());
    Voice voice;
    voice.setAgent(settings.voiceAgent());
    voice.setReview(settings.voiceReview());
    backend.setAnswering(settings.answerHere());
    QObject::connect(&settings, &Settings::changed, &voice, [&] {
        backend.setAnswering(settings.answerHere());
        voice.setAgent(settings.voiceAgent());
        voice.setReview(settings.voiceReview());
    });
    // Turned off, from the settings or `ilha off`: it goes, a moment later so
    // that whoever asked has its answer.
    QObject::connect(&settings, &Settings::changed, &app, [&] {
        if (settings.disabled())
            QTimer::singleShot(200, &app, &QCoreApplication::quit);
    });
    Qml::expose({&translator, &theme, &backend, &surface, &notifications, &settings, &store, &voice});
    engine.addImageProvider("ilha", notifications.createImageProvider());
    engine.loadFromModule("Ilha", "Main");
    if (engine.rootObjects().isEmpty())
        return 1;
    // Main.qml leaves the window hidden, since it becomes a layer surface
    // only before it is first shown.
    if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst())) {
        Surface::attach(window);
        window->show();
        if (!looking)
            surface.keepOnTop(window);
        QObject::connect(&backend, &Backend::showRequested, window, [window] {
            QMetaObject::invokeMethod(window, "expand");
        });
        backend.setCommandHandler([&notifications, &voice, &settings, window](const QByteArray &line) {
            if (line == "off") {
                settings.setDisabled(true);
                return QByteArray("ok");
            }
            return answer(notifications, voice, line, window);
        });
    }

    // `omarchy agent look app` runs the app offscreen with these set, to see
    // the window without a display: size it to OMARCHY_LOOK_SIZE when given,
    // press the keys in OMARCHY_LOOK_KEYS through the window's Shortcuts,
    // save it once it has settled, and quit.
    if (const QString shot = qEnvironmentVariable("OMARCHY_LOOK_SCREENSHOT"); !shot.isEmpty()) {
        const QStringList size = qEnvironmentVariable("OMARCHY_LOOK_SIZE").split('x');
        if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()); window && size.size() == 2)
            window->resize(size[0].toInt(), size[1].toInt());
        // OMARCHY_LOOK_VOICE: listening (at a level, "listening:0.7"),
        // transcribing, or sent or failed with a text ("sent:Fix the tests").
        if (const QString look = qEnvironmentVariable("OMARCHY_LOOK_VOICE"); !look.isEmpty()) {
            const QString state = look.section(':', 0, 0);
            const QString rest = look.section(':', 1);
            voice.preview(state, state == "listening" ? rest.toDouble() : 0, state == "listening" ? QString() : rest);
        }
        const QStringList keys = qEnvironmentVariable("OMARCHY_LOOK_KEYS").split(' ', Qt::SkipEmptyParts);
        for (int i = 0; i < keys.size(); ++i) {
            QTimer::singleShot(800 + i * 300, &app, [&engine, key = QKeySequence(keys[i])] {
                for (QObject *shortcut : engine.rootObjects().constFirst()->findChildren<QObject *>()) {
                    if (qstrcmp(shortcut->metaObject()->className(), "QQuickShortcut") != 0
                        || !shortcut->property("enabled").toBool())
                        continue;
                    // A Shortcut has one sequence, or several (Return and Enter).
                    QStringList sequences = shortcut->property("sequences").toStringList();
                    sequences << shortcut->property("sequence").toString();
                    if (std::any_of(sequences.cbegin(), sequences.cend(),
                                    [&key](const QString &sequence) { return QKeySequence(sequence) == key; })) {
                        QMetaObject::invokeMethod(shortcut, "activated");
                        break;
                    }
                }
            });
        }
        // OMARCHY_LOOK_GROUP: a group of the settings opened, as a click on it would.
        if (const QString group = qEnvironmentVariable("OMARCHY_LOOK_GROUP"); !group.isEmpty()) {
            QTimer::singleShot(800 + keys.size() * 300 + 200, &app, [&engine, group] {
                engine.rootObjects().constFirst()->setProperty("openGroup", group);
            });
        }
        const int delay = qEnvironmentVariableIsSet("OMARCHY_LOOK_DELAY_MS") ? qEnvironmentVariableIntValue("OMARCHY_LOOK_DELAY_MS") : 1500;
        QTimer::singleShot(800 + keys.size() * 300 + delay, &app, [&engine, shot] {
            if (auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst()))
                window->grabWindow().save(shot);
            QCoreApplication::quit();
        });
    }

    return app.exec();
}
