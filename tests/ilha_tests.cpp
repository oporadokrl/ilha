#include <QStandardPaths>
#include <QCryptographicHash>
#include <QDBusArgument>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDBusServer>
#include <QDir>
#include <QJsonArray>
#include <sys/stat.h>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QSignalSpy>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQmlContext>
#include <QQmlExpression>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include <memory>
#include <optional>

#include "backend.h"
#include "notifications.h"
#include "glass.h"
#include "settings.h"
#include "singletons.h"
#include "store.h"
#include "surface.h"
#include "theme.h"
#include "translator.h"
#include "voice.h"

#include <QQmlExtensionPlugin>
// Main.qml's module, as the app links it.
Q_IMPORT_QML_PLUGIN(IlhaPlugin)

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

// An executable plugin in the folder.
QString plugin(const QString &directory, const QString &name, const QByteArray &body) {
    const QString path = directory + "/" + name;
    write(path, "#!/bin/bash\n" + body + "\n");
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return path;
}

// The island has stopped springing: a click before would fall outside what
// it shows of itself so far, on a slow machine.
bool settled(QQuickWindow *window) {
    std::function<QQuickItem *(QQuickItem *)> find = [&](QQuickItem *from) -> QQuickItem * {
        if (from->objectName() == "island")
            return from;
        for (auto *child : from->childItems())
            if (auto *found = find(child))
                return found;
        return nullptr;
    };
    auto *island = find(window->contentItem());
    auto near = [&](const char *now, const char *target) {
        return std::abs(island->property(now).toReal() - island->property(target).toReal()) < 1;
    };
    return island && near("springWidth", "targetWidth") && near("springHeight", "targetHeight")
        && std::abs(island->property("scale").toReal() - 1) < 0.01;
}

// What the island shows for each plugin, by id.
QString textOf(const Backend &backend, const QString &id) {
    for (const QVariant &item : backend.items())
        if (item.toMap().value("id") == id)
            return item.toMap().value("text").toString();
    return {};
}

QStringList ids(const Backend &backend) {
    QStringList found;
    for (const QVariant &item : backend.items())
        found << item.toMap().value("id").toString();
    return found;
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// The island's window offscreen, with its own folder, theme, language and
// settings, so a test never depends on the desktop's.
struct Island {
    QTemporaryDir dir;
    Translator translator{dir.path() + "/language"};
    Theme theme{dir.path()};
    Backend backend{(QDir(dir.path()).mkpath("plugins"), dir.path() + "/plugins"), false};
    Surface surface;
    Notifications notes{dir.path() + "/state"};
    Settings settings{dir.path() + "/config"};
    Store store{dir.path() + "/plugins", QUrl::fromLocalFile(dir.path() + "/remote/"), false};
    Voice voice;
    QQmlApplicationEngine engine;
    QQuickWindow *window = nullptr;

    bool open() {
        QCoreApplication::installTranslator(&translator);
        Qml::expose({&translator, &theme, &backend, &surface, &notes, &settings, &store, &voice});
        engine.addImageProvider("ilha", notes.createImageProvider());
        engine.loadFromModule("Ilha", "Main");
        if (engine.rootObjects().isEmpty())
            return false;
        window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        if (!window)
            return false;
        window->show();
        if (!QTest::qWaitForWindowExposed(window))
            return false;
        window->requestActivate();
        return QTest::qWaitForWindowActive(window);
    }
    ~Island() { QCoreApplication::removeTranslator(&translator); }
    QQuickItem *find(const QString &name) const { return item(window->contentItem(), name); }
    QString plugins() const { return dir.path() + "/plugins"; }
};

// How many of the window's items with this objectName are shown.
int shown(QQuickItem *from, const QString &name) {
    int count = 0;
    for (auto *child : from->childItems())
        count += (child->objectName() == name && child->isVisible()) + shown(child, name);
    return count;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

} // namespace

class IlhaTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void linesBecomeStatuses() {
        QTemporaryDir dir;
        Backend backend(dir.path(), false);
        backend.push("music", R"({"text": "Song", "icon": "x", "detail": "Artist", "progress": 1.5})");
        const QVariantMap item = backend.items().value(0).toMap();
        QCOMPARE(item.value("text").toString(), QString("Song"));
        QCOMPARE(item.value("detail").toString(), QString("Artist"));
        // Progress stays within the bar.
        QCOMPARE(item.value("progress").toDouble(), 1.0);

        // Plain text is a status too, and so is a line that isn't valid JSON.
        backend.push("music", "Paused");
        QCOMPARE(textOf(backend, "music"), QString("Paused"));
        backend.push("music", "{not json");
        QCOMPARE(textOf(backend, "music"), QString("{not json"));

        // An empty line or text hides it.
        backend.push("music", R"({"text": ""})");
        QVERIFY(backend.items().isEmpty());
        QVERIFY(backend.featured().isEmpty());
    }

    void minimalRunsOnlyThePluginsThatShowChanges() {
        QTemporaryDir dir;
        // The charger can take the whole island; the clock only tells the time.
        plugin(dir.path(), "battery", R"(echo '{"text": "50%", "splash": false}'; sleep 60)");
        plugin(dir.path(), "clock", R"(echo '{"text": "12:00", "always": true}'; sleep 60)");
        Backend backend(dir.path(), false, nullptr, true);
        QTRY_COMPARE(textOf(backend, "battery"), QString("50%"));
        QTest::qWait(300);
        QCOMPARE(backend.items().size(), 1); // the clock never started
        backend.setMinimal(false);
        QTRY_COMPARE(textOf(backend, "clock"), QString("12:00"));
        backend.setMinimal(true); // stopped, and gone from the island
        QCOMPARE(textOf(backend, "clock"), QString());
        QCOMPARE(textOf(backend, "battery"), QString("50%"));
        // A status pushed from outside still arrives.
        backend.push("note", R"({"text": "From a script"})");
        QCOMPARE(textOf(backend, "note"), QString("From a script"));
    }

    void whatWhisperInventsIsNoPrompt() {
        QCOMPARE(Voice::clean(" [BLANK_AUDIO]\n Revise os testes.\n (música) "), QString("Revise os testes."));
        QCOMPARE(Voice::clean("Legendas pela comunidade Amara.org"), QString());
        QCOMPARE(Voice::clean("Obrigado."), QString());
        QCOMPARE(Voice::clean("[Música]"), QString());
        QCOMPARE(Voice::clean("Obrigado pela ajuda com o deploy"), QString("Obrigado pela ajuda com o deploy"));

        // Two seconds of quiet, one of speech, two of quiet: the speech, and
        // a little of the quiet either side.
        QByteArray pcm(16000 * 2 * 5, '\0');
        auto *samples = reinterpret_cast<qint16 *>(pcm.data());
        for (int i = 32000; i < 48000; ++i)
            samples[i] = qint16(i % 2 ? 8000 : -8000);
        const QByteArray trimmed = Voice::trim(pcm);
        QCOMPARE(trimmed.size() / 2, 16000 + 2 * 4800);
    }

    void aVoiceIsHeardOverTheMicrophonesOwnHiss() {
        // A loud hiss, as a microphone with its gain up gives: not a voice,
        // and the island stays calm. Then someone speaks over it.
        auto sound = [](double loudness, int ms) {
            QByteArray pcm(16 * ms * 2, '\0');
            auto *samples = reinterpret_cast<qint16 *>(pcm.data());
            for (int i = 0; i < 16 * ms; ++i)
                samples[i] = qint16((i % 2 ? 1 : -1) * loudness * 32767 * (0.8 + 0.4 * ((i * 7919) % 100) / 100.0));
            return pcm;
        };
        Voice voice;
        QSignalSpy spoke(&voice, &Voice::speakingChanged);
        for (int i = 0; i < 20; ++i)
            voice.hear(sound(0.06, 50));
        QVERIFY(!voice.speaking());
        QVERIFY(voice.level() < 0.2);
        for (int i = 0; i < 6; ++i)
            voice.hear(sound(0.5, 50));
        QVERIFY(voice.speaking());
        QVERIFY(voice.level() > 0.5);
        QCOMPARE(spoke.count(), 1);
    }

    void theVoiceGoesToTheFavoriteOrTheAgentChosen() {
        QTemporaryDir dir;
        {
            Settings settings(dir.path());
            QCOMPARE(settings.voiceAgent(), QString());
            settings.setVoiceAgent("codex");
            settings.setVoiceAgent("rm -rf"); // not an agent's id: the favorite
            QCOMPARE(settings.voiceAgent(), QString());
            settings.setVoiceAgent("codex");
        }
        QCOMPARE(Settings(dir.path()).voiceAgent(), QString("codex"));
        {
            Settings settings(dir.path());
            QVERIFY(!settings.bottom());
            settings.setBottom(true);
        }
        QVERIFY(Settings(dir.path()).bottom());
        qunsetenv("ILHA_AGENT_PROMPT");
        QCOMPARE(Voice::promptCommand("", "Fix it"), QStringList({"omarchy-agent-prompt", "Fix it"}));
        QCOMPARE(Voice::promptCommand("codex", "Fix it"),
                 QStringList({"omarchy-agent", "--agent", "codex", "--prompt", "Fix it"}));
    }

    void whatIsSaidGoesToTheAgentAsOnePrompt() {
        QTemporaryDir dir;
        const QString sent = dir.path() + "/sent";
        plugin(dir.path(), "transcribe", R"(test -s "$1" && echo ' Corrija o "teste"; `ls` & $HOME ')");
        plugin(dir.path(), "prompt", "printf '%s' \"$1\" > " + sent.toUtf8() + "; printf '%s' \"$#\" >> " + sent.toUtf8());
        qputenv("ILHA_TRANSCRIBE", (dir.path() + "/transcribe").toUtf8());
        qputenv("ILHA_AGENT_PROMPT", (dir.path() + "/prompt").toUtf8());
        Voice voice;
        voice.transcribe(QByteArray(32000, '\1'));
        QCOMPARE(voice.state(), QString("transcribing"));
        QTRY_COMPARE(voice.state(), QString("sent"));
        QCOMPARE(voice.text(), QString(R"(Corrija o "teste"; `ls` & $HOME)"));
        QTRY_VERIFY(QFileInfo(sent).size() > 0);
        QFile file(sent);
        QVERIFY(file.open(QIODevice::ReadOnly));
        // As said, in one argument, never through a shell.
        QCOMPARE(QString::fromUtf8(file.readAll()), QString(R"(Corrija o "teste"; `ls` & $HOME1)"));
        QVERIFY(!QFile::exists(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation) + "/ilha-voice.wav"));

        // Silence written down as a caption: nothing goes.
        QFile::remove(sent);
        plugin(dir.path(), "transcribe", "echo 'Legendas pela comunidade Amara.org'");
        voice.transcribe(QByteArray(32000, '\1'));
        QTRY_COMPARE(voice.state(), QString("failed"));
        QCOMPARE(voice.text(), QString("Didn't catch that"));
        QTest::qWait(200);
        QVERIFY(!QFile::exists(sent));

        // No transcriber: it says so.
        qputenv("ILHA_TRANSCRIBE", (dir.path() + "/nothing-here").toUtf8());
        voice.transcribe(QByteArray(32000, '\1'));
        QTRY_COMPARE(voice.state(), QString("failed"));
        voice.cancel();
        QCOMPARE(voice.state(), QString("idle"));
        qunsetenv("ILHA_TRANSCRIBE");
        qunsetenv("ILHA_AGENT_PROMPT");
    }

    void urgentThenFreshThenPriorityGoesInFront() {
        QTemporaryDir dir;
        Backend backend(dir.path(), false);
        backend.push("clock", R"({"text": "12:00", "priority": -10})");
        backend.push("battery", R"({"text": "80%", "priority": -5})");
        QCOMPARE(backend.featured().value("id").toString(), QString("battery"));

        backend.push("clock", R"({"text": "12:01", "priority": -10, "flash": 0.2})");
        QCOMPARE(backend.featured().value("id").toString(), QString("clock"));
        // After the flash it goes back to its place.
        QTRY_COMPARE(backend.featured().value("id").toString(), QString("battery"));

        // A line that follows doesn't cut a flash short; hiding does.
        backend.push("clock", R"({"text": "12:02", "priority": -10, "flash": 0.4})");
        backend.push("clock", R"({"text": "12:03", "priority": -10})");
        QCOMPARE(backend.featured().value("id").toString(), QString("clock"));
        QVERIFY(backend.featured().value("fresh").toBool());
        QTRY_COMPARE(backend.featured().value("id").toString(), QString("battery"));
        backend.push("clock", R"({"text": "12:04", "priority": -10, "flash": 5})");
        backend.push("clock", "");
        backend.push("clock", R"({"text": "12:05", "priority": -10})");
        QCOMPARE(backend.featured().value("id").toString(), QString("battery"));

        backend.push("mail", R"({"text": "3 new", "urgent": true, "priority": -20})");
        backend.push("volume", R"({"text": "40%", "timeout": 5})");
        QCOMPARE(backend.featured().value("id").toString(), QString("mail"));
        // The list keeps a steady order: urgent, then by priority.
        QCOMPARE(ids(backend), QStringList({"mail", "volume", "battery", "clock"}));
    }

    void aSwitchIsAControlNotNews() {
        QTemporaryDir dir;
        Backend backend(dir.path(), false);
        backend.push("awake", R"({"text": "Stay awake", "switch": true, "on": false, "priority": 50})");
        // Listed, but never the one in front, however high it ranks.
        QCOMPARE(ids(backend), QStringList({"awake"}));
        QVERIFY(backend.featured().isEmpty());
        backend.push("clock", R"({"text": "12:00", "priority": -10})");
        QCOMPARE(backend.featured().value("id").toString(), QString("clock"));
        auto awake = [&] {
            for (const QVariant &item : backend.items())
                if (item.toMap().value("id") == "awake")
                    return item.toMap();
            return QVariantMap();
        };
        QVERIFY(awake().value("switch").toBool());
        QVERIFY(!awake().value("on").toBool());
        backend.push("awake", R"({"text": "Staying awake", "switch": true, "on": true})");
        QVERIFY(awake().value("on").toBool());
        QVERIFY(!awake().value("close").toBool());
        // A button for what happens on the screen closes the island first.
        backend.push("awake", R"({"text": "Record", "switch": true, "close": true})");
        QVERIFY(awake().value("close").toBool());
        QCOMPARE(backend.featured().value("id").toString(), QString("clock"));
    }

    void aPanelIsAMonthOrRows() {
        QTemporaryDir dir;
        Backend backend(dir.path(), false);
        backend.push("clock", R"({"text": "12:00", "panel": "month", "marks": ["2026-12-25", "no", "2026-1-1"]})");
        QVariantMap panel = backend.items().first().toMap().value("panel").toMap();
        QCOMPARE(panel.value("kind").toString(), QString("month"));
        // Only real dates are marks.
        QCOMPARE(panel.value("marks").toStringList(), QStringList({"2026-12-25"}));
        QVERIFY(panel.value("rows").toList().isEmpty());
        // A month can have rows under it: the events ahead.
        backend.push("clock", R"({"text": "12:00", "panel": "month", "rows": [{"text": "Lunch", "click": true}]})");
        panel = backend.items().first().toMap().value("panel").toMap();
        QCOMPARE(panel.value("rows").toList().size(), 1);
        QVERIFY(panel.value("rows").toList().first().toMap().value("clickable").toBool());

        QJsonArray rows;
        for (int i = 0; i < 20; ++i)
            rows.append(QJsonObject{{"text", QString("row %1").arg(i)}, {"click", i == 1}});
        rows.insert(0, QJsonObject{{"detail", "no text, no row"}});
        backend.push("weather", QJsonDocument(QJsonObject{{"text", "19°"}, {"panel", rows}, {"action", "Refresh"}})
                                    .toJson(QJsonDocument::Compact));
        QVariantMap weather;
        for (const QVariant &item : backend.items())
            if (item.toMap().value("id") == "weather")
                weather = item.toMap();
        panel = weather.value("panel").toMap();
        QCOMPARE(panel.value("kind").toString(), QString("rows"));
        const QVariantList list = panel.value("rows").toList();
        QCOMPARE(list.size(), 12);
        QCOMPARE(list.first().toMap().value("text").toString(), QString("row 0"));
        QVERIFY(list.at(1).toMap().value("clickable").toBool());
        QCOMPARE(weather.value("action").toString(), QString("Refresh"));

        // Anything else is no panel at all.
        backend.push("odd", R"({"text": "x", "panel": 7})");
        for (const QVariant &item : backend.items())
            if (item.toMap().value("id") == "odd")
                QVERIFY(item.toMap().value("panel").toMap().isEmpty());
    }

    void aRowClickReachesThePlugin() {
        QTemporaryDir dir;
        plugin(dir.path(), "echo", R"(echo ready; while read -r line; do echo "got $line"; done)");
        Backend backend(dir.path(), false);
        QTRY_COMPARE(textOf(backend, "echo"), QString("ready"));
        backend.activateRow("echo", 3);
        QTRY_COMPARE(textOf(backend, "echo"), QString("got click 3"));
        backend.activateRow("echo", -1); // Nothing for a row that can't be.
    }

    void aSecondNotificationTakesTheSameCard() {
        Island island;
        QVERIFY(island.open());
        island.notes.notify("Chat", 0, "", "First", "The first one, arriving", {}, {}, -1);
        QTRY_VERIFY(island.find("bannerRow") && island.find("bannerRow")->isVisible());
        auto *bannerRow = island.find("bannerRow");
        QTRY_VERIFY(bannerRow->property("item").value<QQuickItem *>() != nullptr);
        QPointer<QQuickItem> card = bannerRow->property("item").value<QQuickItem *>();
        QTRY_COMPARE(card->property("data_").toMap().value("summary").toString(), QString("First"));
        // Another before the first is gone: the same card, filled again.
        island.notes.notify("Chat", 0, "", "Second", "The second one, close behind", {}, {}, -1);
        QTRY_COMPARE(card->property("data_").toMap().value("summary").toString(), QString("Second"));
        QVERIFY(card);
        QCOMPARE(bannerRow->property("item").value<QQuickItem *>(), card.data());
        // Whole at once, not growing from nothing.
        QVERIFY(card->height() >= card->property("implicitHeight").toReal() - 0.5);
        QCOMPARE(shown(island.window->contentItem(), "note"), 1);
        // Gone, the banner leaves no room behind it in the open island.
        QTRY_VERIFY_WITH_TIMEOUT(!bannerRow->isVisible(), 8000);
    }

    void theNotchJoinsTheEdge() {
        Island island;
        QVERIFY(island.open());
        auto *shape = island.find("island");
        auto *ear = island.find("ear");
        QVERIFY(shape && ear);
        QVERIFY(!ear->isVisible());
        QQmlExpression on(qmlContext(island.window), island.window, "Settings.notch = true");
        on.evaluate();
        QTRY_VERIFY(ear->isVisible());
        QCOMPARE(shape->property("topLeftRadius").toReal(), 0.0);
        QVERIFY(shape->property("bottomLeftRadius").toReal() > 0);
        QTRY_COMPARE(shape->property("color").value<QColor>(), QColor(Qt::black));
        QQmlExpression(qmlContext(island.window), island.window, "Settings.notchColor = 'pink'").evaluate();
        QTRY_COMPARE(shape->property("color").value<QColor>(), QColor("#ffd1dc"));
        QVERIFY(island.window->property("words").value<QColor>().lightnessF() < 0.3);
        // A color of one's own: white words on a dark one.
        QQmlExpression(qmlContext(island.window), island.window, "Settings.notchColor = '#203040'").evaluate();
        QTRY_COMPARE(shape->property("color").value<QColor>(), QColor("#203040"));
        QVERIFY(island.window->property("words").value<QColor>().lightnessF() > 0.7);
    }

    void anAlarmAtTheEdgeIsOnlyItsSides() {
        Island island;
        QVERIFY(island.open());
        auto *shape = island.find("island");
        auto *alarm = island.find("alarmEdge");
        QVERIFY(shape && alarm);
        island.backend.push("claude", R"({"text": "Claude needs you", "urgent": true})");
        QTRY_COMPARE(island.backend.featured().value("id").toString(), QString("claude"));
        // Away from the edge the island's own border is the alarm.
        QVERIFY(!alarm->isVisible());
        QCOMPARE(qvariant_cast<QObject *>(shape->property("border"))->property("width").toInt(), 1);
        QQmlExpression(qmlContext(island.window), island.window, "Settings.notch = true").evaluate();
        // At it, a line of its own that the edge clips, and no border to run
        // along the edge and push the contents in.
        QTRY_VERIFY(alarm->isVisible());
        QCOMPARE(qvariant_cast<QObject *>(shape->property("border"))->property("width").toInt(), 0);
        QCOMPARE(alarm->property("topLeftRadius").toReal(), 0.0);
        QCOMPARE(qvariant_cast<QObject *>(alarm->property("anchors"))->property("topMargin").toReal(), -1.0);
    }

    void theBatteryAlertsBelow15Percent() {
        QTemporaryDir dir, bin;
        const QString level = bin.path() + "/level";
        auto at = [&](int percent) {
            QFile file(level);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(QByteArray::number(percent));
        };
        at(15);
        const QByteArray fake = R"sh(case $1 in
-e) echo /org/freedesktop/UPower/devices/battery_BAT0 ;;
-i) printf 'state: discharging\npercentage: %s%%\n' "$(cat LEVEL)" ;;
*) while sleep 0.5; do echo changed; done ;;
esac)sh";
        plugin(bin.path(), "upower", QByteArray(fake).replace("LEVEL", level.toUtf8()));
        QVERIFY(QFile::copy(QFINDTESTDATA("../src/examples/battery"), dir.path() + "/battery"));
        QVERIFY(QFile(dir.path() + "/battery").setPermissions(QFile::ReadOwner | QFile::ExeOwner));
        const QByteArray path = qgetenv("PATH");
        qputenv("PATH", bin.path().toUtf8() + ":" + path);
        Backend backend(dir.path(), false);
        auto urgent = [&] {
            for (const QVariant &entry : backend.items())
                if (entry.toMap().value("id") == "battery")
                    return entry.toMap().value("urgent").toBool();
            return false;
        };
        QTRY_COMPARE(textOf(backend, "battery"), QString("15%"));
        QVERIFY(!urgent());
        QVERIFY(backend.splash().isEmpty());
        at(14);
        QTRY_VERIFY(urgent());
        QTRY_COMPARE(backend.splash().value("color").toString(), QString("red"));
        qputenv("PATH", path);
    }

    void aStatusWithAWindowGoesToIt() {
        QTemporaryDir dir, bin;
        const QString asked = bin.path() + "/asked";
        plugin(bin.path(), "hyprctl", "echo \"$*\" >>" + asked.toUtf8() + "; echo ok");
        const QByteArray path = qgetenv("PATH");
        qputenv("PATH", bin.path().toUtf8() + ":" + path);
        Backend backend(dir.path(), false);
        backend.push("claude", R"({"text": "Needs you", "window": "0x55aa"})");
        backend.push("other", R"({"text": "x", "window": "0x1; rm -rf"})");
        for (const QVariant &entry : backend.items()) {
            const QVariantMap item = entry.toMap();
            QCOMPARE(item.value("clickable").toBool(), item.value("id") == "claude");
        }
        backend.activate("other");
        backend.activate("claude");
        QTRY_VERIFY(lines(asked) == 1);
        QFile file(asked);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(file.readAll().contains("address:0x55aa"));
        qputenv("PATH", path);
    }

    void aClickOnAStatusWithAWindowGoesThereClosed() {
        QTemporaryDir bin;
        const QString asked = bin.path() + "/asked";
        plugin(bin.path(), "hyprctl", "echo \"$*\" >>" + asked.toUtf8() + "; echo ok");
        const QByteArray path = qgetenv("PATH");
        qputenv("PATH", bin.path().toUtf8() + ":" + path);
        Island island;
        QVERIFY(island.open());
        island.backend.push("claude", R"({"text": "Claude needs you", "urgent": true, "window": "0x77"})");
        QTRY_COMPARE(island.backend.featured().value("id").toString(), QString("claude"));
        auto *capsule = island.find("island");
        QVERIFY(capsule);
        QTRY_VERIFY(!island.window->property("splashing").toBool());
        QTest::qWait(500);
        QTest::mouseClick(island.window, Qt::LeftButton, {},
                          capsule->mapToScene(QPointF(capsule->width() / 2, capsule->height() / 2)).toPoint());
        QTRY_COMPARE(lines(asked), 1);
        QVERIFY(!island.window->property("expanded").toBool());
        qputenv("PATH", path);
    }

    void aPluginStuckInALoopIsHeldInCheck() {
        QTemporaryDir dir;
        Backend backend(dir.path(), false);
        // Thousands of lines at once, and the last of them is where it stands.
        plugin(dir.path(), "burst", R"(i=0; while [ $i -lt 1500 ]; do echo '{"text": "n'$i'"}'; i=$((i+1)); done; echo '{"text": "last"}'; sleep 100000)");
        QTRY_COMPARE_WITH_TIMEOUT(textOf(backend, "burst"), QString("last"), 10000);
        // One that never stops is stopped, and says so.
        plugin(dir.path(), "runaway", R"(yes '{"text": "again"}')");
        auto errorOf = [&](const QString &id) {
            for (const QVariant &entry : backend.items())
                if (entry.toMap().value("id").toString() == id)
                    return entry.toMap().value("error").toString();
            return QString();
        };
        QTRY_COMPARE_WITH_TIMEOUT(errorOf("runaway"), QString("exited"), 10000);
        // The same for one that never stops complaining, and one that says a
        // little (its tail is kept) isn't touched.
        plugin(dir.path(), "grumbler", R"(yes 'something is wrong again and again' >&2)");
        QTRY_COMPARE_WITH_TIMEOUT(errorOf("grumbler"), QString("exited"), 10000);
        plugin(dir.path(), "quiet", R"(echo 'a short note' >&2; echo '{"text": "fine"}'; sleep 100000)");
        QTRY_COMPARE_WITH_TIMEOUT(textOf(backend, "quiet"), QString("fine"), 10000);
        QCOMPARE(errorOf("quiet"), QString());
    }

    void aSocketThatNeverEndsALineIsDropped() {
        QTemporaryDir dir;
        Backend backend(dir.path(), false);
        QVERIFY(backend.listen(dir.path() + "/ilha.sock"));
        QLocalSocket client;
        client.connectToServer(dir.path() + "/ilha.sock");
        QVERIFY(client.waitForConnected(1000));
        const QByteArray chunk(1 << 18, 'x');
        for (int i = 0; i < 12 && client.state() == QLocalSocket::ConnectedState; ++i) {
            client.write(chunk);
            client.waitForBytesWritten(200);
            QTest::qWait(20);
        }
        QTRY_VERIFY(client.state() != QLocalSocket::ConnectedState);
        // And only so many questions wait at once.
        QList<QLocalSocket *> asking;
        for (int i = 0; i < 17; ++i) {
            auto *socket = new QLocalSocket(&backend);
            socket->connectToServer(dir.path() + "/ilha.sock");
            QVERIFY(socket->waitForConnected(1000));
            socket->write(QByteArray("ask q ") + R"({"question": "Which?", "options": [{"label": "Red"}]})" + "\n");
            asking << socket;
        }
        QTRY_VERIFY(asking.last()->canReadLine());
        QCOMPARE(asking.last()->readLine().trimmed(), QByteArray("none"));
        QVERIFY(!asking.first()->canReadLine());
    }

    void aQuestionIsAnsweredInTheIsland() {
        // Outlives the island, still asking when it closes.
        QLocalSocket left;
        Island island;
        QVERIFY(island.open());
        const QString socket = island.dir.path() + "/ilha.sock";
        QVERIFY(island.backend.listen(socket));
        auto ask = [&](QLocalSocket &client) {
            client.connectToServer(socket);
            QVERIFY(client.waitForConnected(1000));
            client.write(QByteArray("ask q ")
                         + R"({"header": "Color", "question": "Which?", "options": [{"label": "Red"}, {"label": "Blue", "description": "cool"}]})"
                         + "\n");
            QTRY_VERIFY(island.window->property("questioning").toBool());
            QTRY_VERIFY(settled(island.window));
        };
        auto click = [&](const QString &name) {
            auto *target = island.find(name);
            QVERIFY(target);
            QTest::mouseClick(island.window, Qt::LeftButton, {},
                              target->mapToScene(QPointF(target->width() / 2, target->height() / 2)).toPoint());
        };

        // A choice goes back to whoever asked, and the question goes.
        QLocalSocket first;
        ask(first);
        QCOMPARE(island.backend.asking().value("question").toString(), QString("Which?"));
        QCOMPARE(island.backend.asking().value("options").toList().size(), 2);
        click("askOption");
        QTRY_VERIFY(first.canReadLine());
        QCOMPARE(first.readLine().trimmed(), QByteArray("answer Red"));
        QTRY_VERIFY(!island.window->property("questioning").toBool());

        // Answering elsewhere says so.
        QLocalSocket second;
        ask(second);
        click("askElsewhere");
        QTRY_VERIFY(second.canReadLine());
        QCOMPARE(second.readLine().trimmed(), QByteArray("none"));
        QTRY_VERIFY(!island.window->property("questioning").toBool());

        // One who goes away takes its question with it.
        QLocalSocket gone;
        ask(gone);
        gone.disconnectFromServer();
        QTRY_VERIFY(!island.window->property("questioning").toBool());

        // Turned off, or with nothing to choose from, it is sent back at once.
        QLocalSocket nothing;
        nothing.connectToServer(socket);
        QVERIFY(nothing.waitForConnected(1000));
        nothing.write(QByteArray("ask q ") + R"({"question": "Which?", "options": []})" + "\n");
        QTRY_VERIFY(nothing.canReadLine());
        QCOMPARE(nothing.readLine().trimmed(), QByteArray("none"));
        island.backend.setAnswering(false);
        QLocalSocket off;
        off.connectToServer(socket);
        QVERIFY(off.waitForConnected(1000));
        off.write(QByteArray("ask q ") + R"({"question": "Which?", "options": [{"label": "Red"}]})" + "\n");
        QTRY_VERIFY(off.canReadLine());
        QCOMPARE(off.readLine().trimmed(), QByteArray("none"));
        QVERIFY(!island.window->property("questioning").toBool());
        island.backend.setAnswering(true);
        ask(left);
    }

    // A permission, as the hook puts it in the island: what is about to run
    // shown, and Allow or Deny going back to Claude; or, answered in the
    // terminal first (a new line of the session's record), gone.
    void aPermissionIsAnsweredThroughTheHook() {
        QProcess probe;
        probe.start("jq", {"--version"});
        if (!probe.waitForFinished(3000) || probe.exitCode() != 0)
            QSKIP("jq isn't installed");
        const QString binary = QCoreApplication::applicationDirPath() + "/ilha";
        if (!QFileInfo(binary).isExecutable())
            QSKIP("ilha isn't built beside the tests");
        QTemporaryDir runtime;
        QTemporaryDir bin;
        QVERIFY(QFile::setPermissions(runtime.path(), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::link(binary, bin.path() + "/ilha"));
        plugin(bin.path(), "hyprctl", "echo '[]'");
        const QByteArray runtimeBefore = qgetenv("XDG_RUNTIME_DIR");
        qputenv("XDG_RUNTIME_DIR", runtime.path().toUtf8());
        Island island;
        QVERIFY(island.open());
        QVERIFY(island.backend.listen(Backend::defaultSocketPath()));
        const QString transcript = runtime.path() + "/session.jsonl";
        auto start = [&](QProcess &hook, const QByteArray &input) {
            QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
            env.insert("PATH", bin.path() + ":" + env.value("PATH"));
            env.insert("XDG_RUNTIME_DIR", runtime.path());
            env.insert("HOME", runtime.path());
            hook.setProcessEnvironment(env);
            hook.setProgram(QString(ILHA_SOURCE_DIR) + "/hooks/claude-code");
            hook.start();
            QVERIFY(hook.waitForStarted());
            hook.write(input);
            hook.closeWriteChannel();
            QTRY_VERIFY_WITH_TIMEOUT(island.window->property("questioning").toBool(), 15000);
            QTRY_VERIFY(settled(island.window));
        };
        const QByteArray bash = QByteArray(R"json({"hook_event_name": "PermissionRequest", "tool_name": "Bash", "session_id": "p1", "cwd": "/x/proj", "transcript_path": ")json")
            + transcript.toUtf8()
            + QByteArray(R"json(", "tool_input": {"command": "rm -rf build", "description": "Delete the build folder"}})json");
        QVERIFY(QFile(transcript).open(QIODevice::WriteOnly));

        // Allow.
        {
            QProcess hook;
            start(hook, bash);
            const QVariantMap asked = island.backend.asking();
            QCOMPARE(asked.value("header").toString(), QString("Bash"));
            QCOMPARE(asked.value("question").toString(), QString("Delete the build folder"));
            QCOMPARE(asked.value("body").toString(), QString("rm -rf build"));
            QCOMPARE(asked.value("options").toList().size(), 2);
            auto *allow = island.find("askOption");
            QVERIFY(allow);
            QTest::mouseClick(island.window, Qt::LeftButton, {},
                              allow->mapToScene(QPointF(allow->width() / 2, allow->height() / 2)).toPoint());
            QVERIFY(hook.waitForFinished(15000));
            const QJsonObject out = QJsonDocument::fromJson(hook.readAllStandardOutput()).object().value("hookSpecificOutput").toObject();
            QCOMPARE(out.value("hookEventName").toString(), QString("PermissionRequest"));
            QCOMPARE(out.value("decision").toObject().value("behavior").toString(), QString("allow"));
        }
        // Deny, with a reason for Claude.
        {
            QProcess hook;
            start(hook, bash);
            island.backend.answer(1);
            QVERIFY(hook.waitForFinished(15000));
            const QJsonObject decision = QJsonDocument::fromJson(hook.readAllStandardOutput()).object()
                                             .value("hookSpecificOutput").toObject().value("decision").toObject();
            QCOMPARE(decision.value("behavior").toString(), QString("deny"));
            QVERIFY(!decision.value("message").toString().isEmpty());
        }
        // Answered in the terminal: the session's record grows, and the question goes.
        {
            QProcess hook;
            start(hook, bash);
            QFile record(transcript);
            QVERIFY(record.open(QIODevice::WriteOnly | QIODevice::Append));
            record.write("{\"type\": \"user\", \"message\": {}}\n");
            record.close();
            QTRY_VERIFY_WITH_TIMEOUT(!island.window->property("questioning").toBool(), 5000);
            QTRY_COMPARE_WITH_TIMEOUT(hook.state(), QProcess::NotRunning, 15000);
            QVERIFY(hook.readAllStandardOutput().trimmed().isEmpty());
        }
        // Questions and plans are not handled here.
        {
            QProcess hook;
            QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
            env.insert("PATH", bin.path() + ":" + env.value("PATH"));
            env.insert("XDG_RUNTIME_DIR", runtime.path());
            env.insert("HOME", runtime.path());
            hook.setProcessEnvironment(env);
            hook.setProgram(QString(ILHA_SOURCE_DIR) + "/hooks/claude-code");
            hook.start();
            hook.write(R"({"hook_event_name": "PermissionRequest", "tool_name": "AskUserQuestion", "session_id": "p1", "tool_input": {}})");
            hook.closeWriteChannel();
            QVERIFY(hook.waitForFinished(5000));
            QVERIFY(!island.window->property("questioning").toBool());
        }
        qputenv("XDG_RUNTIME_DIR", runtimeBefore);
    }

    // Which screen the island sits on: the choice is kept (and only a name that
    // can be one), and read as the compositor's, the focused one, or a named one.
    void theScreenIsChosen() {
        QTemporaryDir dir;
        {
            Settings settings(dir.path());
            QCOMPARE(settings.monitor(), QString());
            settings.setMonitor("DP-2");
            QCOMPARE(settings.monitor(), QString("DP-2"));
            settings.setMonitor("../x y; rm");
            QCOMPARE(settings.monitor(), QString());
            settings.setMonitor("focused");
        }
        QCOMPARE(Settings(dir.path()).monitor(), QString("focused"));

        const QStringList screens{"eDP-1", "DP-2"};
        QCOMPARE(Surface::pickScreen("", "DP-2", screens), QString());          // the compositor's
        QCOMPARE(Surface::pickScreen("focused", "DP-2", screens), QString("DP-2"));
        QCOMPARE(Surface::pickScreen("focused", "", screens), QString());       // none known yet
        QCOMPARE(Surface::pickScreen("eDP-1", "DP-2", screens), QString("eDP-1"));
        QCOMPARE(Surface::pickScreen("HDMI-A-1", "DP-2", screens), QString());  // not connected: stays
        QCOMPARE(Surface::pickScreen("focused", "HDMI-A-1", screens), QString());

        // The setting, as the island shows it.
        Island island;
        QVERIFY(island.open());
        auto *screen = island.find("screen");
        QVERIFY(screen);
        QCOMPARE(screen->property("currentIndex").toInt(), 0);
        island.settings.setMonitor("focused");
        QTRY_COMPARE(screen->property("currentIndex").toInt(), 1);
        island.settings.setMonitor("DP-9"); // gone: still shown, to be changed from
        QTRY_COMPARE(screen->property("currentText").toString(), QString("DP-9"));
    }

    // The question on show answered by number, or given back, from a key: the
    // island's own (Shortcuts) and `ilha answer`, which is a line on the socket.
    void aQuestionIsAnsweredFromTheKeyboard() {
        Island island;
        QVERIFY(island.open());
        const QString socket = island.dir.path() + "/ilha.sock";
        QVERIFY(island.backend.listen(socket));
        QLocalSocket control;
        control.connectToServer(socket);
        QVERIFY(control.waitForConnected(1000));
        auto say = [&](const QByteArray &line) {
            control.write(line + "\n");
            for (int waited = 0; !control.canReadLine() && waited < 3000; waited += 20)
                QTest::qWait(20);
            return control.canReadLine() ? control.readLine().trimmed() : QByteArray("(nothing)");
        };
        auto ask = [&](QLocalSocket &client, bool multi) {
            client.connectToServer(socket);
            QVERIFY(client.waitForConnected(1000));
            client.write(QByteArray("ask q ") + R"({"question": "Which?", "multi": )" + (multi ? "true" : "false")
                         + R"(, "options": [{"label": "Red"}, {"label": "Blue"}]})" + "\n");
            QTRY_VERIFY(island.window->property("questioning").toBool());
        };
        QCOMPARE(say("answer 1"), QByteArray("none")); // nothing on show
        QLocalSocket first;
        ask(first, false);
        QCOMPARE(say("answer 7"), QByteArray("ok")); // no such option: nothing happens
        QTest::qWait(150);
        QVERIFY(!first.canReadLine());
        QCOMPARE(say("answer 2"), QByteArray("ok"));
        QTRY_VERIFY(first.canReadLine());
        QCOMPARE(first.readLine().trimmed(), QByteArray("answer Blue"));
        QLocalSocket second;
        ask(second, false);
        QVERIFY(say("answer 0").startsWith("error"));
        QVERIFY(say("answer x").startsWith("error"));
        QCOMPARE(say("answer terminal"), QByteArray("ok"));
        QTRY_VERIFY(second.canReadLine());
        QCOMPARE(second.readLine().trimmed(), QByteArray("none"));
        // Several: the number ticks, and Enter sends them.
        QLocalSocket several;
        ask(several, true);
        QCOMPARE(say("answer 1"), QByteArray("ok"));
        QCOMPARE(say("answer 2"), QByteArray("ok"));
        QTest::qWait(150);
        QVERIFY(!several.canReadLine());
        QVERIFY(QMetaObject::invokeMethod(island.find("askView"), "send"));
        QTRY_VERIFY(several.canReadLine());
        QCOMPARE(several.readLine().trimmed(), QByteArray("answer Red, Blue"));
        // The island's own keys.
        QLocalSocket keyed;
        ask(keyed, false);
        QTRY_VERIFY(settled(island.window));
        QTest::keyClick(island.window, Qt::Key_1);
        QTRY_VERIFY(keyed.canReadLine());
        QCOMPARE(keyed.readLine().trimmed(), QByteArray("answer Red"));
        QLocalSocket escaped;
        ask(escaped, false);
        QTRY_VERIFY(settled(island.window));
        QTest::keyClick(island.window, Qt::Key_Escape);
        QTRY_VERIFY(escaped.canReadLine());
        QCOMPARE(escaped.readLine().trimmed(), QByteArray("none"));
    }

    // Off altogether: from the settings, with a second click, or `ilha off`; the
    // launcher and D-Bus then get nothing until `ilha on`.
    void theIslandIsTurnedOff() {
        Island island;
        QVERIFY(island.open());
        auto *button = island.find("turnOffButton");
        QVERIFY(button);
        QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
        QVERIFY(!island.settings.disabled());
        QVERIFY(button->property("armed").toBool());
        QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
        QVERIFY(island.settings.disabled());

        const QString binary = QCoreApplication::applicationDirPath() + "/ilha";
        if (!QFileInfo(binary).isExecutable())
            QSKIP("ilha isn't built beside the tests");
        QTemporaryDir config;
        QTemporaryDir runtime;
        QVERIFY(QFile::setPermissions(runtime.path(), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("XDG_CONFIG_HOME", config.path());
        env.insert("XDG_RUNTIME_DIR", runtime.path());
        env.insert("QT_QPA_PLATFORM", "offscreen");
        auto run = [&](const QStringList &arguments) {
            QProcess process;
            process.setProcessEnvironment(env);
            process.start(binary, arguments);
            return process.waitForFinished(15000) ? process.exitCode() : -1;
        };
        QCOMPARE(run({"off"}), 0);
        QVERIFY(Settings(config.path() + "/ilha").disabled());
        QCOMPARE(run({}), 0); // started while off: leaves at once
        QVERIFY(Settings(config.path() + "/ilha").disabled());
    }

    // A plan to approve: approved, kept in the making, or sent back with words.
    void aPlanIsApprovedInTheIsland() {
        QProcess probe;
        probe.start("jq", {"--version"});
        if (!probe.waitForFinished(3000) || probe.exitCode() != 0)
            QSKIP("jq isn't installed");
        const QString binary = QCoreApplication::applicationDirPath() + "/ilha";
        if (!QFileInfo(binary).isExecutable())
            QSKIP("ilha isn't built beside the tests");
        QTemporaryDir runtime;
        QTemporaryDir bin;
        QVERIFY(QFile::setPermissions(runtime.path(), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::link(binary, bin.path() + "/ilha"));
        plugin(bin.path(), "hyprctl", "echo '[]'");
        const QByteArray runtimeBefore = qgetenv("XDG_RUNTIME_DIR");
        qputenv("XDG_RUNTIME_DIR", runtime.path().toUtf8());
        Island island;
        QVERIFY(island.open());
        QVERIFY(island.backend.listen(Backend::defaultSocketPath()));
        auto run = [&](const std::function<void()> &answer, QJsonObject &out) {
            QProcess hook;
            QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
            env.insert("PATH", bin.path() + ":" + env.value("PATH"));
            env.insert("XDG_RUNTIME_DIR", runtime.path());
            env.insert("HOME", runtime.path());
            hook.setProcessEnvironment(env);
            hook.setProgram(QString(ILHA_SOURCE_DIR) + "/hooks/claude-code");
            hook.start();
            hook.write(QByteArray(R"json({"hook_event_name": "PreToolUse", "tool_name": "ExitPlanMode", "session_id": "pl", "cwd": "/x/proj", "tool_input": {"plan": "1. Do it\n2. Test it"}})json"));
            hook.closeWriteChannel();
            QTRY_VERIFY_WITH_TIMEOUT(island.window->property("questioning").toBool(), 15000);
            QTRY_VERIFY(settled(island.window));
            const QVariantMap asked = island.backend.asking();
            QCOMPARE(asked.value("header").toString(), QString("Plan"));
            QVERIFY(asked.value("body").toString().contains("Test it"));
            answer();
            QTRY_COMPARE_WITH_TIMEOUT(hook.state(), QProcess::NotRunning, 15000);
            out = QJsonDocument::fromJson(hook.readAllStandardOutput()).object().value("hookSpecificOutput").toObject();
        };
        QJsonObject out;
        run([&] { island.backend.answer(0); }, out);
        QCOMPARE(out.value("permissionDecision").toString(), QString("allow"));
        run([&] { island.backend.answer(1); }, out);
        QCOMPARE(out.value("permissionDecision").toString(), QString("deny"));
        QJsonObject changes;
        run([&] { island.backend.reply("also add tests"); }, changes);
        QCOMPARE(changes.value("permissionDecision").toString(), QString("deny"));
        QVERIFY(changes.value("permissionDecisionReason").toString().contains("also add tests"));
        // Given back to the terminal: nothing is said, and its own dialog asks.
        run([&] { island.backend.answer(-1); }, out);
        QVERIFY(out.isEmpty());
        qputenv("XDG_RUNTIME_DIR", runtimeBefore);
    }

    // Several of the options ticked and sent together, or words of one's own.
    void severalAnswersAndOneOfOnesOwnAreSent() {
        Island island;
        QVERIFY(island.open());
        const QString socket = island.dir.path() + "/ilha.sock";
        QVERIFY(island.backend.listen(socket));
        auto ask = [&](QLocalSocket &client, bool multi) {
            client.connectToServer(socket);
            QVERIFY(client.waitForConnected(1000));
            client.write(QByteArray("ask q ") + R"({"question": "Which?", "multi": )" + (multi ? "true" : "false")
                         + R"(, "other": true, "options": [{"label": "Red"}, {"label": "Blue"}, {"label": "Green"}]})" + "\n");
            QTRY_VERIFY(island.window->property("questioning").toBool());
            QTRY_VERIFY(settled(island.window));
        };
        auto click = [&](const char *name) {
            auto *target = island.find(name);
            QVERIFY(target);
            QTest::mouseClick(island.window, Qt::LeftButton, {},
                              target->mapToScene(QPointF(target->width() / 2, target->height() / 2)).toPoint());
        };
        auto call = [&](const char *name, int index) {
            auto *view = island.find("askView");
            QVERIFY(view);
            QVERIFY(QMetaObject::invokeMethod(view, name, Q_ARG(QVariant, index)));
        };

        // Several: ticking sends nothing, and nothing ticked can't be sent.
        QLocalSocket several;
        ask(several, true);
        click("askConfirm");
        QTest::qWait(200);
        QVERIFY(!several.canReadLine());
        call("pick", 0);
        call("pick", 2);
        call("pick", 0); // ticked again: off
        call("pick", 0);
        click("askConfirm");
        QTRY_VERIFY(several.canReadLine());
        QCOMPARE(several.readLine().trimmed(), QByteArray("answer Red, Green"));
        QTRY_VERIFY(!island.window->property("questioning").toBool());

        // One, with words of one's own that stand for it.
        QLocalSocket own;
        ask(own, false);
        auto *field = island.find("askOther");
        QVERIFY(field);
        field->setProperty("text", "Purple, please");
        QVERIFY(QMetaObject::invokeMethod(island.find("askView"), "send"));
        QTRY_VERIFY(own.canReadLine());
        QCOMPARE(own.readLine().trimmed(), QByteArray("answer Purple, please"));

        // Several and some words of one's own, together.
        QLocalSocket both;
        ask(both, true);
        call("pick", 1);
        island.find("askOther")->setProperty("text", "Teal");
        QVERIFY(QMetaObject::invokeMethod(island.find("askView"), "send"));
        QTRY_VERIFY(both.canReadLine());
        QCOMPARE(both.readLine().trimmed(), QByteArray("answer Blue, Teal"));
    }

    // Claude Code's hook, `ilha ask` and the island, together: the question
    // Claude asks comes back answered, for it to skip its own.
    void claudesQuestionIsAnsweredThroughTheHook() {
        QProcess probe;
        probe.start("jq", {"--version"});
        if (!probe.waitForFinished(3000) || probe.exitCode() != 0)
            QSKIP("jq isn't installed");
        const QString binary = QCoreApplication::applicationDirPath() + "/ilha";
        if (!QFileInfo(binary).isExecutable())
            QSKIP("ilha isn't built beside the tests");
        QTemporaryDir runtime;
        QTemporaryDir bin;
        QVERIFY(QFile::setPermissions(runtime.path(), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        QVERIFY(QFile::link(binary, bin.path() + "/ilha"));
        plugin(bin.path(), "hyprctl", "echo '[]'");
        const QByteArray runtimeBefore = qgetenv("XDG_RUNTIME_DIR");
        qputenv("XDG_RUNTIME_DIR", runtime.path().toUtf8());
        Island island;
        QVERIFY(island.open());
        QVERIFY(island.backend.listen(Backend::defaultSocketPath()));

        QProcess hook;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert("PATH", bin.path() + ":" + env.value("PATH"));
        env.insert("XDG_RUNTIME_DIR", runtime.path());
        env.insert("HOME", runtime.path());
        hook.setProcessEnvironment(env);
        hook.setProgram(QString(ILHA_SOURCE_DIR) + "/hooks/claude-code");
        hook.start();
        QVERIFY(hook.waitForStarted());
        hook.write(R"({"hook_event_name": "PreToolUse", "tool_name": "AskUserQuestion", "session_id": "s1", "cwd": "/x/proj",
            "tool_input": {"questions": [{"question": "Which?", "header": "Color", "multiSelect": true,
              "options": [{"label": "Red", "description": "warm"}, {"label": "Blue", "description": "cool"}]}]}})");
        hook.closeWriteChannel();
        QTRY_VERIFY_WITH_TIMEOUT(island.window->property("questioning").toBool(), 15000);
        QTRY_VERIFY(settled(island.window));
        QCOMPARE(island.backend.asking().value("detail").toString(), QString("proj"));
        // Both ticked, and sent together.
        QVERIFY(island.backend.asking().value("multi").toBool());
        auto *view = island.find("askView");
        QVERIFY(view);
        QVERIFY(QMetaObject::invokeMethod(view, "pick", Q_ARG(QVariant, 0)));
        QVERIFY(QMetaObject::invokeMethod(view, "pick", Q_ARG(QVariant, 1)));
        QVERIFY(QMetaObject::invokeMethod(view, "send"));
        QTRY_COMPARE_WITH_TIMEOUT(hook.state(), QProcess::NotRunning, 15000);
        const QJsonObject out = QJsonDocument::fromJson(hook.readAllStandardOutput()).object()
                                    .value("hookSpecificOutput").toObject();
        QCOMPARE(out.value("permissionDecision").toString(), QString("allow"));
        const QJsonObject input = out.value("updatedInput").toObject();
        QCOMPARE(input.value("answers").toObject().value("Which?").toString(), QString("Red, Blue"));
        QCOMPARE(input.value("questions").toArray().size(), 1);
        qputenv("XDG_RUNTIME_DIR", runtimeBefore);
    }

    void whatIsSaidCanBeReviewedFirst() {
        QTemporaryDir dir;
        plugin(dir.path(), "transcribe", "echo fix the tests");
        qputenv("ILHA_TRANSCRIBE", (dir.path() + "/transcribe").toUtf8());
        Voice voice;
        voice.setReview(true);
        voice.transcribe(QByteArray(32000, '\1'));
        QTRY_COMPARE(voice.state(), QString("typing"));
        QCOMPARE(voice.text(), QString("fix the tests"));
        voice.cancel();
        qunsetenv("ILHA_TRANSCRIBE");
    }

    void aSurfaceOverTheIslandIsSeen() {
        // As the bar comes back over it after the shell restarts.
        const QByteArray over = R"({"eDP-1": {"levels": {"0": [{"namespace": "wallpaper"}],
            "2": [{"namespace": "ilha"}, {"namespace": "omarchy-bar"}]}}})";
        QVERIFY(Surface::covered(over, "ilha"));
        const QByteArray under = R"({"eDP-1": {"levels": {"2": [{"namespace": "omarchy-bar"}, {"namespace": "ilha"}],
            "3": [{"namespace": "launcher"}]}}})";
        QVERIFY(!Surface::covered(under, "ilha"));
        // Another monitor's top layer is another stack.
        const QByteArray apart = R"({"DP-1": {"levels": {"2": [{"namespace": "ilha"}]}},
            "eDP-1": {"levels": {"2": [{"namespace": "omarchy-bar"}]}}})";
        QVERIFY(!Surface::covered(apart, "ilha"));
        QVERIFY(!Surface::covered("not json", "ilha"));
    }

    void aDayRowClickReachesThePlugin() {
        QTemporaryDir dir;
        plugin(dir.path(), "echo", R"(echo ready; while read -r line; do echo "got $line"; done)");
        Backend backend(dir.path(), false);
        QTRY_COMPARE(textOf(backend, "echo"), QString("ready"));
        backend.activateDayRow("echo", "2026-12-11", 1);
        QTRY_COMPARE(textOf(backend, "echo"), QString("got click 2026-12-11 1"));
        // Nothing for a day that isn't a date.
        backend.activateDayRow("echo", "tomorrow; rm", 0);
        backend.activateDayRow("echo", "2026-12-12", 2);
        QTRY_COMPARE(textOf(backend, "echo"), QString("got click 2026-12-12 2"));
    }

    void aPanelFieldSendsWhatIsWritten() {
        Island island;
        const QString heard = island.dir.path() + "/heard";
        plugin(island.plugins(), "clock",
               QStringLiteral("say() { printf '%s\\n' \"{\\\"text\\\": \\\"12:00\\\", \\\"priority\\\": 50, \\\"panel\\\": \\\"month\\\", "
                              "\\\"input\\\": {\\\"hint\\\": \\\"New event\\\", \\\"note\\\": \\\"$1\\\", \\\"clear\\\": $2}}\"; }\n"
                              "say '' false\n"
                              "while read -r line; do echo \"$line\" >> %1; "
                              "case $line in enter*) say done true ;; type*) say typed false ;; esac; done").arg(heard).toUtf8());
        island.backend.reload();
        QTRY_COMPARE(textOf(island.backend, "clock"), QString("12:00"));
        QVERIFY(island.open());
        QTest::keyClick(island.window, Qt::Key_Space);
        island.window->setProperty("selected", 0);
        QTest::keyClick(island.window, Qt::Key_Return);
        QTRY_VERIFY(island.find("month"));
        auto *field = island.find("inputField");
        QVERIFY(field);
        QTRY_VERIFY(field->isVisible());
        QCOMPARE(island.find("inputHint")->property("text").toString(), QString("New event"));
        QTest::qWait(1500); // the island done growing
        QTest::mouseClick(island.window, Qt::LeftButton, {},
                          field->mapToScene(QPointF(field->width() / 2, field->height() / 2)).toPoint());
        QTRY_VERIFY(field->hasActiveFocus());
        // Letters that are shortcuts elsewhere, and a space, are written.
        for (const char c : QByteArray("Sushi com Carla sexta"))
            QTest::keyClick(island.window, c);
        QCOMPARE(field->property("text").toString(), QString("Sushi com Carla sexta"));
        QCOMPARE(island.window->property("settingsOpen").toBool(), false);
        QTRY_VERIFY(lines(heard) >= 1);
        QTRY_COMPARE(island.find("inputNote")->property("text").toString(), QString("typed"));
        // Backspace takes a letter back, and the panel stays.
        QTest::keyClick(island.window, Qt::Key_Backspace);
        QCOMPARE(field->property("text").toString(), QString("Sushi com Carla sext"));
        QCOMPARE(island.window->property("panelId").toString(), QString("clock"));
        QTest::keyClick(island.window, 'a');
        // Enter sends it, and the plugin empties the field.
        QTest::keyClick(island.window, Qt::Key_Return);
        QTRY_COMPARE(field->property("text").toString(), QString());
        QTRY_COMPARE(island.find("inputNote")->property("text").toString(), QString("done"));
        QFile file(heard);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QString all = QString::fromUtf8(file.readAll());
        QVERIFY2(all.contains("type Sushi com Carla sexta\n"), qPrintable(all));
        QVERIFY2(all.endsWith("enter Sushi com Carla sexta\n"), qPrintable(all));
        // The panel stays open through all of it.
        QCOMPARE(island.window->property("panelId").toString(), QString("clock"));
        // Escape empties the field, then leaves it, then closes the panel.
        QTest::keyClick(island.window, 'x');
        QTest::keyClick(island.window, Qt::Key_Escape);
        QCOMPARE(field->property("text").toString(), QString());
        QVERIFY(field->hasActiveFocus());
        QTest::keyClick(island.window, Qt::Key_Escape);
        QVERIFY(!field->hasActiveFocus());
        QCOMPARE(island.window->property("panelId").toString(), QString("clock"));
        QTest::keyClick(island.window, Qt::Key_Escape);
        QTRY_COMPARE(island.window->property("panelId").toString(), QString());
    }

    void clickingADayListsItsOwnEvents() {
        Island island;
        const QString today = QDate::currentDate().toString("yyyy-MM-dd");
        QJsonObject days{{today, QJsonArray{QJsonObject{{"text", "Lunch"}, {"detail", "12:00"}, {"click", true}},
                                            QJsonObject{{"text", "Gym"}}}},
                         {"no-date", QJsonArray{QJsonObject{{"text", "never"}}}}};
        island.backend.push("clock", QJsonDocument(QJsonObject{{"text", "12:00"}, {"priority", 50}, {"panel", "month"},
                                                               {"marks", QJsonArray{today}},
                                                               {"rows", QJsonArray{QJsonObject{{"text", "Ahead"}}}},
                                                               {"days", days}})
                                         .toJson(QJsonDocument::Compact));
        const QVariantMap panel = island.backend.items().first().toMap().value("panel").toMap();
        QCOMPARE(panel.value("days").toMap().keys(), QStringList({today}));
        QVERIFY(island.open());
        QTest::keyClick(island.window, Qt::Key_Space);
        island.window->setProperty("selected", 0);
        QTest::keyClick(island.window, Qt::Key_Return);
        QTRY_VERIFY(island.find("month"));
        // The events ahead, before a day is chosen.
        QTRY_COMPARE(shown(island.window->contentItem(), "panelRow"), 1);
        QCOMPARE(shown(island.window->contentItem(), "dayName"), 0);

        QList<QQuickItem *> cells;
        std::function<void(QQuickItem *)> walk = [&](QQuickItem *from) {
            for (auto *child : from->childItems()) {
                if (child->objectName() == "monthDay" && child->isVisible())
                    cells << child;
                walk(child);
            }
        };
        walk(island.window->contentItem());
        QVERIFY(cells.size() >= 35);
        QQuickItem *todayCell = nullptr, *otherCell = nullptr;
        for (auto *cell : cells) {
            if (cell->property("today").toBool())
                todayCell = cell;
            else if (cell->property("inMonth").toBool() && !otherCell)
                otherCell = cell;
        }
        QVERIFY(todayCell && otherCell);
        auto click = [&](QQuickItem *cell) {
            QTest::mouseClick(island.window, Qt::LeftButton, {},
                              cell->mapToScene(QPointF(cell->width() / 2, cell->height() / 2)).toPoint());
        };

        QTRY_VERIFY(settled(island.window));

        // A day with events: its name, then its own rows.
        click(todayCell);
        QTRY_COMPARE(island.window->property("monthDay").toString(), today);
        QTRY_COMPARE(shown(island.window->contentItem(), "panelRow"), 2);
        QCOMPARE(shown(island.window->contentItem(), "dayName"), 1);
        QCOMPARE(shown(island.window->contentItem(), "dayEmpty"), 0);
        // A day without: says so.
        click(otherCell);
        QTRY_COMPARE(shown(island.window->contentItem(), "dayEmpty"), 1);
        QCOMPARE(shown(island.window->contentItem(), "panelRow"), 0);
        // The same day again goes back to the events ahead.
        click(otherCell);
        QTRY_COMPARE(island.window->property("monthDay").toString(), QString());
        QTRY_COMPARE(shown(island.window->contentItem(), "panelRow"), 1);
        // Closing the panel forgets the day.
        click(todayCell);
        QTRY_COMPARE(island.window->property("monthDay").toString(), today);
        QTest::keyClick(island.window, Qt::Key_Escape);
        QTest::keyClick(island.window, Qt::Key_Escape);
        QTRY_COMPARE(island.window->property("monthDay").toString(), QString());
    }

    void controlsReachThePlugin() {
        QTemporaryDir dir;
        plugin(dir.path(), "echo", R"(echo ready; while read -r line; do echo "got $line"; done)");
        Backend backend(dir.path(), false);
        QTRY_COMPARE(textOf(backend, "echo"), QString("ready"));
        backend.control("echo", 2);
        QTRY_COMPARE(textOf(backend, "echo"), QString("got control 2"));
    }

    void controlsAreKeptToFiveWithIcons() {
        QTemporaryDir dir;
        Backend backend(dir.path(), false);
        backend.push("player", R"({"text": "Song", "controls": [{"icon": "a", "text": "Back"}, {"text": "no icon"},
            {"icon": "b"}, {"icon": "c"}, {"icon": "d"}, {"icon": "e"}, {"icon": "f"}]})");
        for (const QVariant &item : backend.items()) {
            if (item.toMap().value("id") != "player")
                continue;
            const QVariantList controls = item.toMap().value("controls").toList();
            QCOMPARE(controls.size(), 5);
            QCOMPARE(controls.first().toMap().value("text").toString(), QString("Back"));
            QCOMPARE(controls.at(1).toMap().value("icon").toString(), QString("b"));
            return;
        }
        QFAIL("no player");
    }

    void aSplashTakesTheIslandAMoment() {
        QTemporaryDir dir;
        Backend backend(dir.path(), false);
        QSignalSpy changed(&backend, &Backend::splashChanged);
        backend.push("battery", R"({"text": "80%", "detail": "Charging"})");
        QVERIFY(backend.splash().isEmpty());
        backend.push("battery", R"({"text": "80%", "detail": "Charging", "splash": 0.3})");
        QCOMPARE(backend.splash().value("id").toString(), QString("battery"));
        QVERIFY(changed.count() >= 1);
        // It follows its plugin while it lasts, then goes.
        backend.push("battery", R"({"text": "81%"})");
        QCOMPARE(backend.splash().value("text").toString(), QString("81%"));
        QTRY_VERIFY(backend.splash().isEmpty());
        // And ends early when asked.
        backend.push("battery", R"({"text": "81%", "splash": true})");
        QVERIFY(!backend.splash().isEmpty());
        backend.endSplash();
        QVERIFY(backend.splash().isEmpty());

        // A splash of its own: its look over the plugin's, which the tile keeps.
        backend.push("battery", R"({"text": "81%", "icon": "B", "splash": {"icon": "P", "detail": "Unplugged", "color": "yellow", "seconds": 0.3}})");
        QCOMPARE(backend.splash().value("icon").toString(), QString("P"));
        QCOMPARE(backend.splash().value("detail").toString(), QString("Unplugged"));
        QCOMPARE(backend.splash().value("text").toString(), QString("81%"));
        QCOMPARE(backend.items().first().toMap().value("icon").toString(), QString("B"));
        QTRY_VERIFY(backend.splash().isEmpty());
    }

    void settingsAreKeptAndSurviveARestart() {
        QTemporaryDir dir;
        {
            Settings settings(dir.path());
            QVERIFY(!settings.compactBattery());
            QSignalSpy changed(&settings, &Settings::changed);
            settings.setCompactBattery(true);
            QCOMPARE(changed.count(), 1);
            settings.setCompactBattery(true);
            QCOMPARE(changed.count(), 1);
        }
        QVERIFY(Settings(dir.path()).compactBattery());
        {
            Settings settings(dir.path());
            QCOMPARE(settings.alertSeconds(), 10);
            settings.setAlertSeconds(30);
            settings.setAlertSeconds(100000); // held to ten minutes
        }
        QCOMPARE(Settings(dir.path()).alertSeconds(), 600);
        // Each setting keeps the other.
        QVERIFY(Settings(dir.path()).compactBattery());
        // A broken file keeps the defaults.
        {
            Settings settings(dir.path());
            QVERIFY(!settings.hidden());
            settings.setHidden(true);
            QCOMPARE(settings.edgePressure(), 0);
            QVERIFY(!settings.iconSplash());
            settings.setIconSplash(true);
            QVERIFY(!settings.accentBorder());
            settings.setAccentBorder(true);
            settings.setEdgePressure(200);
            settings.setEdgePressure(-5); // never, no less
            QCOMPARE(settings.edgePressure(), -1);
            QVERIFY(settings.minimal());
            settings.showAgain(); // in sight again, with the pressure it had
            QVERIFY(!settings.hidden() && !settings.minimal());
            QCOMPARE(settings.edgePressure(), 200);
            settings.setHidden(true);
            settings.setEdgePressure(99999); // held to three seconds
            QCOMPARE(settings.animationTime(), 100);
            settings.setAnimationTime(150);
            settings.setAnimationTime(-5); // none at all, no less
        }
        QCOMPARE(Settings(dir.path()).animationTime(), 0);
        QVERIFY(Settings(dir.path()).hidden());
        QCOMPARE(Settings(dir.path()).edgePressure(), 3000);
        QVERIFY(Settings(dir.path()).iconSplash());
        QVERIFY(Settings(dir.path()).accentBorder());
        QVERIFY(Settings(dir.path()).compactBattery());
        QFile file(dir.path() + "/settings.json");
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("{not json");
        file.close();
        QVERIFY(!Settings(dir.path()).compactBattery());
    }

    // The store's catalog says what each plugin's file is, to the byte.
    void theCatalogMatchesThePlugins() {
        QFile index(QString(ILHA_SOURCE_DIR) + "/store/index.json");
        QVERIFY(index.open(QIODevice::ReadOnly));
        const QJsonArray plugins = QJsonDocument::fromJson(index.readAll()).object().value("plugins").toArray();
        QVERIFY(plugins.size() >= 10);
        for (const QJsonValue &value : plugins) {
            const QJsonObject plugin = value.toObject();
            QFile file(QString(ILHA_SOURCE_DIR) + "/" + plugin.value("file").toString());
            QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(file.fileName()));
            const QByteArray data = file.readAll();
            QVERIFY2(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex() == plugin.value("sha256").toString(),
                     qPrintable(plugin.value("id").toString() + ": run bin/store-index"));
            QCOMPARE(plugin.value("size").toInteger(), data.size());
            QVERIFY(file.permissions() & QFileDevice::ExeOwner);
            QVERIFY(!plugin.value("name").toObject().value("en").toString().isEmpty());
        }
        // Every bundled example is in it.
        for (const QFileInfo &example : QDir(":/examples").entryInfoList())
            QVERIFY2(std::any_of(plugins.begin(), plugins.end(), [&](const QJsonValue &plugin) {
                         return plugin.toObject().value("id").toString() == example.fileName();
                     }),
                     qPrintable(example.fileName()));
    }

    void theStoreInstallsAndRemoves() {
        QTemporaryDir dir;
        const QString plugins = dir.path() + "/plugins";
        // A repository with one plugin the island wasn't built with, and one
        // whose file isn't what its catalog says.
        const QByteArray hello = "#!/bin/sh\necho hello\nexec cat\n";
        QVERIFY(QDir().mkpath(dir.path() + "/remote/store/plugins"));
        QFile file(dir.path() + "/remote/store/plugins/hello");
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(hello);
        file.close();
        QFile tampered(dir.path() + "/remote/store/plugins/tampered");
        QVERIFY(tampered.open(QIODevice::WriteOnly));
        tampered.write("#!/bin/sh\necho not what was listed\n");
        tampered.close();
        const QString hash = QCryptographicHash::hash(hello, QCryptographicHash::Sha256).toHex();
        QFile index(dir.path() + "/remote/store/index.json");
        QVERIFY(index.open(QIODevice::WriteOnly));
        index.write(QJsonDocument(QJsonObject{{"plugins", QJsonArray{
            QJsonObject{{"id", "hello"}, {"file", "store/plugins/hello"}, {"sha256", hash}, {"size", hello.size()},
                        {"name", QJsonObject{{"en", "Hello"}}}},
            QJsonObject{{"id", "tampered"}, {"file", "store/plugins/tampered"}, {"sha256", hash},
                        {"name", QJsonObject{{"en", "Tampered"}}}},
            QJsonObject{{"id", "../escape"}, {"file", "store/plugins/hello"}, {"sha256", hash}},
            QJsonObject{{"id", "sneaky"}, {"file", "../../etc/passwd"}, {"sha256", hash}},
        }}}).toJson());
        index.close();

        Store store(plugins, QUrl::fromLocalFile(dir.path() + "/remote/"), false);
        auto ids = [](const QVariantList &list) {
            QStringList out;
            for (const QVariant &entry : list)
                out << entry.toMap().value("id").toString();
            return out;
        };
        QVERIFY(store.installed().isEmpty());
        // The bundled examples, before the repository answers.
        QVERIFY(ids(store.available()).contains("clock"));
        QVERIFY(!ids(store.available()).contains("hello"));

        // A bundled one installs from the binary, executable, as built.
        store.install("clock");
        QCOMPARE(ids(store.installed()), QStringList({"clock"}));
        QVERIFY(!ids(store.available()).contains("clock"));
        QFile installed(plugins + "/clock");
        QVERIFY(installed.permissions() & QFileDevice::ExeOwner);
        QFile bundled(":/examples/clock");
        QVERIFY(installed.open(QIODevice::ReadOnly) && bundled.open(QIODevice::ReadOnly));
        QCOMPARE(installed.readAll(), bundled.readAll());

        // The repository's catalog adds what the island lacks, and nothing
        // with an id or a file that could be a path.
        store.refresh();
        QTRY_VERIFY(!store.loading());
        QCOMPARE(store.problem(), QString());
        QVERIFY(ids(store.available()).contains("hello"));
        QVERIFY(!ids(store.available()).contains("../escape"));
        QVERIFY(!ids(store.available()).contains("sneaky"));

        store.install("hello");
        QTRY_COMPARE(store.busy(), QString());
        QCOMPARE(store.problem(), QString());
        QVERIFY(QFile::exists(plugins + "/hello"));

        // A file that isn't what the catalog says is never written.
        store.install("tampered");
        QTRY_COMPARE(store.problem(), QString("mismatch"));
        QVERIFY(!QFile::exists(plugins + "/tampered"));

        store.remove("clock");
        QVERIFY(!QFile::exists(plugins + "/clock"));
        QCOMPARE(ids(store.installed()), QStringList({"hello"}));
        QVERIFY(ids(store.available()).contains("clock"));
        store.remove("../plugins/hello"); // not an id: nothing happens
        QVERIFY(QFile::exists(plugins + "/hello"));
    }

    void theStoreSaysWhenItIsOffline() {
        QTemporaryDir dir;
        Store store(dir.path() + "/plugins", QUrl::fromLocalFile(dir.path() + "/nowhere/"), false);
        store.refresh();
        QTRY_VERIFY(!store.loading());
        QCOMPARE(store.problem(), QString("offline"));
        // The bundled ones are still there to install.
        QVERIFY(!store.available().isEmpty());
    }

    // A browser's notification doesn't repeat the site it came from.
    void aWebNotificationLeavesItsSiteOut() {
        QTemporaryDir dir;
        Notifications notifications(dir.path() + "/state");
        auto bodyOf = [&](const QString &body) {
            const uint id = notifications.notify("Chromium", 0, "", "Ana", body, {}, {}, -1);
            for (const QVariant &note : notifications.list())
                if (note.toMap().value("id").toUInt() == id)
                    return note.toMap().value("body").toString();
            return QString("missing");
        };
        QCOMPARE(bodyOf("web.whatsapp.com\n\nBom dia!"), QString("Bom dia!"));
        QCOMPARE(bodyOf("https://calendar.google.com/\n\nStandup in 5 minutes"), QString("Standup in 5 minutes"));
        QCOMPARE(bodyOf("localhost.test:8080\n\nBuilt"), QString("Built"));
        // Text that only starts like an address keeps all of it.
        QCOMPARE(bodyOf("example.com is down"), QString("example.com is down"));
        QCOMPARE(bodyOf("Visit example.com\n\nNow"), QString("Visit example.com\n\nNow"));
        QCOMPARE(bodyOf("web.whatsapp.com\n\n"), QString("web.whatsapp.com"));
    }

    void aTimeoutHidesTheStatus() {
        QTemporaryDir dir;
        Backend backend(dir.path(), false);
        QSignalSpy changed(&backend, &Backend::itemsChanged);
        backend.push("volume", R"({"text": "40%", "timeout": 0.1})");
        QCOMPARE(textOf(backend, "volume"), QString("40%"));
        QTRY_VERIFY(backend.items().isEmpty());
        QVERIFY(changed.count() >= 2);
    }

    void runsThePluginsAndFollowsTheFolder() {
        QTemporaryDir dir;
        plugin(dir.path(), "one", R"(echo '{"text": "first"}'; exec cat)");
        // Not executable, so not a plugin.
        QVERIFY(write(dir.path() + "/notes.txt", "hello\n"));
        Backend backend(dir.path(), false);
        QTRY_COMPARE(textOf(backend, "one"), QString("first"));
        QCOMPARE(ids(backend), QStringList({"one"}));

        plugin(dir.path(), "two", "echo second; exec cat");
        QTRY_COMPARE(textOf(backend, "two"), QString("second"));

        // An edited plugin starts again.
        QTest::qWait(1100); // a newer modification time
        plugin(dir.path(), "one", R"(echo '{"text": "edited"}'; exec cat)");
        QTRY_COMPARE(textOf(backend, "one"), QString("edited"));

        QVERIFY(QFile::remove(dir.path() + "/two"));
        QTRY_COMPARE(ids(backend), QStringList({"one"}));
    }

    void aFailingPluginSaysWhy() {
        QTemporaryDir dir;
        plugin(dir.path(), "broken", "echo 'needs playerctl' >&2; exit 3");
        Backend backend(dir.path(), false);
        QTRY_COMPARE(backend.featured().value("error").toString(), QString("exited"));
        QCOMPARE(backend.featured().value("errorDetail").toString(), QString("needs playerctl"));
        QCOMPARE(backend.featured().value("name").toString(), QString("broken"));

        // One that finishes cleanly keeps what it last said.
        plugin(dir.path(), "once.sh", "echo done");
        QTRY_COMPARE(textOf(backend, "once.sh"), QString("done"));
        QTest::qWait(200);
        QCOMPARE(textOf(backend, "once.sh"), QString("done"));
    }

    void aClickReachesThePlugin() {
        QTemporaryDir dir;
        plugin(dir.path(), "echo", R"(echo ready; while read -r line; do echo "got $line"; done)");
        Backend backend(dir.path(), false);
        QTRY_COMPARE(textOf(backend, "echo"), QString("ready"));
        backend.activate("echo");
        QTRY_COMPARE(textOf(backend, "echo"), QString("got click"));
    }

    void reloadRestartsThePlugins() {
        QTemporaryDir dir;
        plugin(dir.path(), "count", R"sh(n=$(cat runs 2>/dev/null || echo 0); echo $((n + 1)) > runs; echo "run $((n + 1))"; exec cat)sh");
        Backend backend(dir.path(), false);
        QTRY_COMPARE(textOf(backend, "count"), QString("run 1"));
        backend.reload();
        QTRY_COMPARE(textOf(backend, "count"), QString("run 2"));
    }

    void examplesSeedOnlyANewFolder() {
        QTemporaryDir dir;
        {
            Backend backend(dir.path() + "/plugins", true);
            for (const QString name : {"clock", "volume", "brightness", "battery", "music", "calendar", "weather", "update", "indicators", "agents", "stay-awake", "timer"})
                QVERIFY2(QFileInfo(dir.path() + "/plugins/" + name).isExecutable(), qPrintable(name));
        }
        // A folder the user emptied stays empty.
        for (const QString name : {"clock", "volume", "brightness", "battery", "music", "calendar", "weather", "update", "indicators", "agents", "stay-awake", "timer"})
            QVERIFY(QFile::remove(dir.path() + "/plugins/" + name));
        Backend again(dir.path() + "/plugins", true);
        QVERIFY(QDir(dir.path() + "/plugins").isEmpty());
    }

    void theSocketTakesPushesAndShows() {
        QTemporaryDir dir;
        Backend backend(dir.path(), false);
        QVERIFY(backend.listen(dir.path() + "/ilha.sock"));
        QSignalSpy shown(&backend, &Backend::showRequested);

        QLocalSocket client;
        client.connectToServer(dir.path() + "/ilha.sock");
        QVERIFY(client.waitForConnected(1000));
        client.write("push build {\"text\": \"Build passed\"}\nshow\n");
        QTRY_COMPARE(textOf(backend, "build"), QString("Build passed"));
        QTRY_COMPARE(shown.count(), 1);
        // A push without a status clears it.
        client.write("push build\n");
        QTRY_VERIFY(backend.items().isEmpty());
    }

    void aNotificationShowsAsABannerThenStays() {
        QTemporaryDir dir;
        Notifications notes(dir.path());
        QSignalSpy closed(&notes, &Notifications::notificationClosed);
        const uint id = notes.notify("Chat", 0, "", "Ana", "Hello <b>there</b> &amp; you", {}, {}, -1);
        QCOMPARE(notes.banner(), id);
        QCOMPARE(notes.list().size(), 1);
        const QVariantMap note = notes.list().first().toMap();
        QCOMPARE(note.value("summary").toString(), QString("Ana"));
        // Markup is shown as text, and nothing in it is loaded.
        QCOMPARE(note.value("body").toString(), QString("Hello there & you"));

        // Its banner ends; with no time of its own it stays in the list.
        notes.endBanner();
        QCOMPARE(notes.banner(), 0u);
        QCOMPARE(notes.list().size(), 1);
        QCOMPARE(closed.count(), 0);

        notes.dismiss(id);
        QVERIFY(notes.list().isEmpty());
        QCOMPARE(closed.count(), 1);
        QCOMPARE(closed.first().value(1).toUInt(), uint(Notifications::Dismissed));
    }

    void aTimeOfItsOwnClosesIt() {
        QTemporaryDir dir;
        Notifications notes(dir.path());
        QSignalSpy closed(&notes, &Notifications::notificationClosed);
        notes.notify("Build", 0, "", "Done", "", {}, {}, 100);
        QTRY_VERIFY(notes.list().isEmpty());
        QCOMPARE(closed.first().value(1).toUInt(), uint(Notifications::Expired));
        QCOMPARE(notes.banner(), 0u);
    }

    void aReplacementKeepsItsId() {
        QTemporaryDir dir;
        Notifications notes(dir.path());
        const uint id = notes.notify("Copy", 0, "", "10%", "", {}, {}, -1);
        notes.notify("Other", 0, "", "Hi", "", {}, {}, -1);
        QCOMPARE(notes.notify("Copy", id, "", "50%", "", {}, {}, -1), id);
        QCOMPARE(notes.list().size(), 2);
        // The update comes to the top.
        QCOMPARE(notes.list().first().toMap().value("summary").toString(), QString("50%"));
        // An id that isn't there gets a new one.
        QVERIFY(notes.notify("Copy", 9999, "", "x", "", {}, {}, -1) != 9999u);
    }

    void doNotDisturbKeepsBannersAwayButCritical() {
        QTemporaryDir dir;
        {
            Notifications notes(dir.path());
            notes.setDoNotDisturb(true);
            notes.notify("Chat", 0, "", "Quiet", "", {}, {}, -1);
            QCOMPARE(notes.banner(), 0u);
            QCOMPARE(notes.list().size(), 1);
            const uint critical = notes.notify("Battery", 0, "", "Low", "", {}, {{"urgency", QVariant::fromValue(uchar(2))}}, 1000);
            QCOMPARE(notes.banner(), critical);
            QVERIFY(notes.list().first().toMap().value("critical").toBool());
        }
        // It survives a restart.
        Notifications again(dir.path());
        QVERIFY(again.doNotDisturb());
        again.setDoNotDisturb(false);
        QVERIFY(!QFile::exists(dir.path() + "/dnd"));
    }

    void aClickRunsTheDefaultActionAndButtonsTheirs() {
        QTemporaryDir dir;
        Notifications notes(dir.path());
        QSignalSpy invoked(&notes, &Notifications::actionInvoked);
        const uint id = notes.notify("Mail", 0, "", "New mail", "", {"default", "", "archive", "Archive"}, {}, -1);
        QCOMPARE(notes.list().first().toMap().value("buttons").toStringList(), QStringList({"Archive"}));
        notes.press(id, 0);
        QCOMPARE(invoked.first().value(1).toString(), QString("archive"));
        QVERIFY(notes.list().isEmpty());

        const uint second = notes.notify("Mail", 0, "", "More", "", {"default", ""}, {}, -1);
        QVERIFY(notes.act());
        QCOMPARE(invoked.last().value(0).toUInt(), second);
        QCOMPARE(invoked.last().value(1).toString(), QString("default"));
        QVERIFY(!notes.act());
    }

    void omarchyHintsRunCommands() {
        QTemporaryDir dir;
        Notifications notes(dir.path());
        const QString clicked = dir.filePath("clicked"), pressed = dir.filePath("pressed");
        QVariantMap hints;
        hints["omarchy-glyph"] = QString("\uf021");
        hints["omarchy-exec-argv"] = QString(R"(["touch", ")" + clicked + R"("])");
        const uint id = notes.notify("omarchy-action", 0, "", "Update", "", {}, hints, -1);
        QCOMPARE(notes.list().first().toMap().value("glyph").toString(), QString("\uf021"));
        notes.activate(id);
        QTRY_VERIFY(QFile::exists(clicked));

        hints.remove("omarchy-exec-argv");
        hints["omarchy-actions"] = QString(R"([{"label": "Do it", "argv": ["touch", ")" + pressed + R"("]}])");
        const uint button = notes.notify("omarchy-action", 0, "", "Ask", "", {}, hints, -1);
        QCOMPARE(notes.list().first().toMap().value("buttons").toStringList(), QStringList({"Do it"}));
        notes.press(button, 0);
        QTRY_VERIFY(QFile::exists(pressed));
    }

    void commandsAreHeldToOmarchysRules() {
        QCOMPARE(Notifications::execArgv(R"(["ls", "-l"])"), QStringList({"ls", "-l"}));
        // A program that is an option, a non-string, an empty argv, or not JSON.
        QVERIFY(Notifications::execArgv(R"(["-rf"])").isEmpty());
        QVERIFY(Notifications::execArgv(R"([1])").isEmpty());
        QVERIFY(Notifications::execArgv(R"([])").isEmpty());
        QVERIFY(Notifications::execArgv("rm -rf ~").isEmpty());
        QVERIFY(Notifications::execArgv(R"(["a\u0000b"])").isEmpty());
    }

    void picturesAreLocalAndSafe() {
        QTemporaryDir dir;
        Notifications notes(dir.path());
        auto iconFor = [&](const QString &path) {
            notes.notify("App", 0, "", "Hi", "", {}, {{"image-path", path}}, -1);
            return notes.list().first().toMap().value("icon").toString();
        };
        QCOMPARE(iconFor("/tmp/cover.png"), QString("file:///tmp/cover.png"));
        QCOMPARE(iconFor("file:///tmp/cover.png"), QString("file:///tmp/cover.png"));
        QVERIFY(iconFor("/proc/self/environ").isEmpty());
        QVERIFY(iconFor("/run/user/1000/secret").isEmpty());
        QVERIFY(iconFor("/tmp/../etc/shadow").isEmpty());
        QVERIFY(iconFor("https://example.invalid/tracker.png").isEmpty());
    }

    void aPictureFileIsReadBeforeItsSenderRemovesIt() {
        QTemporaryDir dir;
        Notifications notes(dir.path());
        const QString file = dir.path() + "/icon.png";
        QImage image(8, 8, QImage::Format_RGB32);
        image.fill(Qt::red);
        QVERIFY(image.save(file));
        notes.notify("App", 0, "", "Hi", "", {}, {{"image-path", file}}, -1);
        const QString icon = notes.list().first().toMap().value("icon").toString();
        QVERIFY2(icon.startsWith("image://ilha/data/"), qPrintable(icon));
        // A browser deletes its temporary folder soon after: it is still shown.
        QVERIFY(QFile::remove(file));
        std::unique_ptr<QQuickImageProvider> provider(notes.createImageProvider());
        QSize size;
        const QImage shown = provider->requestImage(icon.mid(13), &size, {});
        QCOMPARE(size, QSize(8, 8));
        QCOMPARE(shown.pixelColor(1, 1), QColor(Qt::red));

        // A file that isn't one, such as a pipe nobody writes to, isn't waited on.
        const QString pipe = dir.path() + "/pipe.png";
        QCOMPARE(mkfifo(pipe.toLocal8Bit().constData(), 0600), 0);
        notes.notify("App", 0, "", "Hi", "", {}, {{"image-path", pipe}}, -1);
        QCOMPARE(notes.list().first().toMap().value("icon").toString(), QUrl::fromLocalFile(pipe).toString());
    }

    void notifyArrivesOverDBusWithItsPixels() {
        // A real D-Bus round trip, straight between two peers: the adaptor
        // answers Notify, and image-data arrives as the bus hands it over.
        QTemporaryDir dir;
        Notifications notes(dir.path());
        QDBusServer server("unix:path=" + dir.filePath("bus"));
        QVERIFY(server.isConnected());
        std::optional<QDBusConnection> served;
        connect(&server, &QDBusServer::newConnection, this, [&](const QDBusConnection &connection) {
            served = connection;
            notes.serve(connection);
        });
        QDBusConnection client = QDBusConnection::connectToPeer(server.address(), "client");
        QVERIFY(client.isConnected());
        QTRY_VERIFY(served.has_value());
        QVERIFY(notes.serving());

        QDBusArgument pixels;
        pixels.beginStructure();
        pixels << 2 << 1 << 8 << true << 8 << 4 << QByteArray("\xff\x00\x00\xff\x00\x00\xff\xff", 8);
        pixels.endStructure();
        QVariantMap hints{{"image-data", QVariant::fromValue(pixels)}, {"urgency", QVariant::fromValue(uchar(1))}};
        QDBusMessage call = QDBusMessage::createMethodCall("", "/org/freedesktop/Notifications",
                                                           "org.freedesktop.Notifications", "Notify");
        call << QString("App") << 0u << QString() << QString("Hi") << QString("<i>there</i>") << QStringList()
             << hints << -1;
        QDBusPendingCall pending = client.asyncCall(call);
        QTRY_VERIFY(pending.isFinished());
        QVERIFY2(!pending.isError(), qPrintable(pending.error().message()));
        const uint id = pending.reply().arguments().first().toUInt();
        QVERIFY(id > 0);

        const QVariantMap note = notes.list().first().toMap();
        QCOMPARE(note.value("body").toString(), QString("there"));
        const QString source = note.value("icon").toString();
        QVERIFY2(source.startsWith("image://ilha/data/"), qPrintable(source));
        std::unique_ptr<NotificationImages> provider(notes.createImageProvider());
        const QString imageId = source.mid(QString("image://ilha/").size());
        QSize size;
        const QImage image = provider->requestImage(imageId, &size, {});
        QCOMPARE(size, QSize(2, 1));
        QCOMPARE(image.pixelColor(0, 0), QColor(255, 0, 0));
        QCOMPARE(image.pixelColor(1, 0), QColor(0, 0, 255));

        // Closing it tells the sender, and forgets the picture.
        QSignalSpy closed(&notes, &Notifications::notificationClosed);
        QDBusMessage close = QDBusMessage::createMethodCall("", "/org/freedesktop/Notifications",
                                                            "org.freedesktop.Notifications", "CloseNotification");
        close << id;
        QDBusPendingCall closing = client.asyncCall(close);
        QTRY_VERIFY(closing.isFinished());
        QCOMPARE(closed.count(), 1);
        QCOMPARE(closed.first().value(1).toUInt(), uint(Notifications::Closed));
        QVERIFY(provider->requestImage(imageId, &size, {}).isNull());
        QDBusConnection::disconnectFromPeer("client");
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    // The island draws as the shell does, from the theme's shell.toml with the
    // user's keys over it.
    void themeFollowsTheShellsSurfaces() {
        QTemporaryDir dir;
        QVERIFY(QDir().mkpath(dir.path() + "/theme"));
        auto write = [](const QString &path, const QByteArray &text) {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(text);
        };
        write(dir.path() + "/theme/colors.toml", "background = \"#101010\"\nforeground = \"#e0e0e0\"\naccent = \"#3366ff\"\n");
        write(dir.path() + "/theme/shell.toml",
              "[hyprland]\nactive-border = \"rgba(33ccffee) rgba(00ff99ee) 45deg\"\n"
              "[notifications]\nbackground = \"#202020\"\nbackground-alpha = 0.5 # half\n"
              "border = \"hyprland.active-border\"\nborder-width = 3\n"
              "[controls]\nnormal-color = foreground\nnormal-fill-alpha = 0.04\n");
        Theme theme(dir.path());
        auto shell = [&] { return theme.shell(); };
        const QColor surface = shell().value("surface").value<QColor>();
        QCOMPARE(surface.name(), QString("#202020"));
        QVERIFY(qAbs(surface.alphaF() - 0.5) < 0.01);
        // A gradient's first stop, through the key it names.
        QCOMPARE(shell().value("border").value<QColor>().name(), QString("#33ccff"));
        QCOMPARE(shell().value("borderWidth").toInt(), 3);
        const QColor fill = shell().value("controlFill").value<QColor>();
        QCOMPARE(fill.name(), QString("#e0e0e0"));
        QVERIFY(qAbs(fill.alphaF() - 0.04) < 0.01);
        // Missing keys fall back as the shell's do.
        QCOMPARE(shell().value("controlBorderWidth").toInt(), 1);
        QCOMPARE(shell().value("text").value<QColor>().name(), QString("#e0e0e0"));

        // The user's own file wins, and is followed live.
        QSignalSpy changed(&theme, &Theme::changed);
        write(dir.path() + "/user-shell.toml", "[notifications]\nborder = \"#ff0000\"\n");
        QTRY_COMPARE(shell().value("border").value<QColor>().name(), QString("#ff0000"));
        QVERIFY(changed.count() >= 1);
    }

    // Glass asks Hyprland for a blur behind the island, again after a
    // reload drops it, and reloads to undo it when turned off.
    void glassAsksHyprlandForItsBlur() {
        QTemporaryDir dir;
        const QString log = dir.path() + "/calls";
        const QString hyprctl = dir.path() + "/hyprctl";
        QFile script(hyprctl);
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write(QString("#!/bin/sh\nprintf '%s\\n' \"$1\" >> '%1'\n").arg(log).toUtf8());
        script.close();
        script.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        auto calls = [&] {
            QFile file(log);
            return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()).split('\n', Qt::SkipEmptyParts)
                                                  : QStringList();
        };

        Settings settings(dir.path() + "/settings");
        Theme theme(dir.path() + "/theme");
        {
            Glass glass(&settings, &theme, hyprctl);
            QTest::qWait(300);
            QVERIFY(calls().isEmpty()); // off: Hyprland is left alone
            settings.setGlass(true);
            QTRY_COMPARE(calls(), QStringList({"eval"}));
            settings.setGlass(true);
            emit settings.changed(); // nothing new to ask
            QTest::qWait(200);
            QCOMPARE(calls().size(), 1);
            emit theme.hyprlandReloaded();
            QTRY_COMPARE(calls(), QStringList({"eval", "eval"}));
            settings.setGlass(false);
            QTRY_COMPARE(calls(), QStringList({"eval", "eval", "reload"}));
            emit theme.hyprlandReloaded(); // off: not asked again
            QTest::qWait(200);
            QCOMPARE(calls().size(), 3);
            settings.setGlass(true);
            QTRY_COMPARE(calls().size(), 4);
        }
        // Quitting with glass on takes the blur away.
        QTRY_COMPARE(calls().value(4), QString("reload"));
        QVERIFY(Glass::rule().contains("^ilha$"));
        // Kept, and read back.
        Settings again(dir.path() + "/settings");
        QVERIFY(again.glass());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void theKeyboardReachesThePlayer() {
        Island island;
        QVERIFY(island.open());
        plugin(island.plugins(), "player", R"(say() { printf '{"text": "%s", "controls": [{"icon": "a"}, {"icon": "b"}, {"icon": "c"}]}\n' "$1"; }
say Song
while read -r line; do say "got $line"; done)");
        QTRY_COMPARE(textOf(island.backend, "player"), QString("Song"));

        // Open, the player is the only row: chosen, it is lit.
        QTest::keyClick(island.window, Qt::Key_Space);
        QTRY_VERIFY(island.find("player") != nullptr);
        QVERIFY(island.window->property("chosenPlayer").value<QVariantMap>().value("id") == "player");
        // Right and left press its last and first buttons; Enter clicks it.
        QTest::keyClick(island.window, Qt::Key_Right);
        QTRY_COMPARE(textOf(island.backend, "player"), QString("got control 2"));
        QTest::keyClick(island.window, Qt::Key_Left);
        QTRY_COMPARE(textOf(island.backend, "player"), QString("got control 0"));
        QTest::keyClick(island.window, Qt::Key_Return);
        QTRY_COMPARE(textOf(island.backend, "player"), QString("got click"));
    }

    void thePlayerCardShowsItsCoverAndTimeAndSeeks() {
        Island island;
        QVERIFY(island.open());
        // A cover: a local picture; a path under /proc is no picture.
        QImage picture(8, 8, QImage::Format_RGB32);
        picture.fill(Qt::red);
        QVERIFY(picture.save(island.dir.path() + "/cover.png"));
        const QString heard = island.dir.path() + "/heard";
        plugin(island.plugins(), "player", (R"(echo '{"text": "Song", "image": ")" + island.dir.path() + R"(/cover.png", "duration": 200, "elapsed": 50, "running": false, "controls": [{"icon": "a"}, {"icon": "b"}, {"icon": "c"}]}'
while read -r line; do echo "$line" >> ')" + heard + "'; done").toUtf8());
        QTRY_COMPARE(textOf(island.backend, "player"), QString("Song"));
        island.backend.push("bad", R"({"text": "x", "image": "/proc/self/environ"})");
        for (const QVariant &entry : island.backend.items())
            if (entry.toMap().value("id") == "bad")
                QVERIFY(entry.toMap().value("image").toString().isEmpty());
        island.backend.push("bad", "");

        QTest::keyClick(island.window, Qt::Key_Space);
        QTRY_VERIFY(island.find("player") && island.find("player")->isVisible());
        auto *cover = island.find("cover");
        auto *bar = island.find("timeBar");
        auto *time = island.find("timeText");
        QVERIFY(cover && bar && time);
        QTRY_VERIFY(cover->isVisible());
        QCOMPARE(time->property("text").toString(), QString("0:50 / 3:20"));

        // A click three quarters along the bar goes there, and only there.
        QTRY_VERIFY(bar->width() > 40);
        QTRY_VERIFY(settled(island.window));
        const QPointF along = bar->mapToScene(QPointF(bar->width() * 0.75, bar->height() / 2));
        QTest::mouseClick(island.window, Qt::LeftButton, {}, along.toPoint());
        QTRY_VERIFY(lines(heard) >= 1);
        QTest::qWait(300);
        QFile file(heard);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray said = file.readAll();
        QVERIFY2(said.startsWith("seek 15"), said.constData());
        QCOMPARE(said.count('\n'), 1);
        file.close();

        // A button too is its own click, not the card's as well.
        auto *button = island.find("control");
        QVERIFY(button);
        QTest::mouseClick(island.window, Qt::LeftButton, {},
                          button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint());
        QTRY_VERIFY(lines(heard) >= 2);
        QTest::qWait(300);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray both = file.readAll();
        QVERIFY2(both.endsWith("control 0\n") && both.count('\n') == 2, both.constData());
    }

    void theWheelGoesToThePluginThatAsks() {
        Island island;
        QVERIFY(island.open());
        const QString heard = island.dir.path() + "/heard";
        // The volume: hidden, but asking for the wheel.
        plugin(island.plugins(), "volume", (R"(echo '{"scroll": true}'; while read -r line; do echo "volume $line" >> ')" + heard + "'; done").toUtf8());
        // Ready before the song is there, so the wait is for this one: a turn
        // while no plugin asks yet would be dropped.
        QTRY_VERIFY_WITH_TIMEOUT(island.backend.scroll(0), 20000);
        // A song playing asks too, above it.
        plugin(island.plugins(), "music", (R"(echo '{"text": "Song", "priority": 3, "scroll": true}'; while read -r line; do echo "music $line" >> ')" + heard + "'; done").toUtf8());
        QTRY_COMPARE(textOf(island.backend, "music"), QString("Song"));
        QVERIFY(!ids(island.backend).contains("volume"));

        // Two notches up over the closed island, one at a time.
        auto *capsule = island.find("island");
        QVERIFY(capsule);
        const QPointF middle = capsule->mapToScene(QPointF(capsule->width() / 2, capsule->height() / 2));
        auto turn = [&](int delta) {
            QWheelEvent wheel(middle, island.window->mapToGlobal(middle), QPoint(), QPoint(0, delta),
                              Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(island.window, &wheel);
        };
        turn(60);
        turn(60); // half and half: one notch
        QTRY_COMPARE(lines(heard), 1);
        // Paused, the song no longer asks: the volume has it.
        island.backend.push("music", R"({"text": "Song", "priority": -20})");
        turn(-120);
        QTRY_COMPARE(lines(heard), 2);
        QFile file(heard);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("music scroll up\nvolume scroll down\n"));
    }

    void notificationsFromOneAppAreOneLineUntilOpened() {
        Island island;
        QVERIFY(island.open());
        for (const char *text : {"one", "two", "three"})
            island.notes.notify("Chat", 0, "", text, "", {}, {}, -1);
        island.notes.notify("Mail", 0, "", "Invoice", "", {}, {}, -1);
        // A critical one is never in a group.
        island.notes.notify("Chat", 0, "", "Urgent", "", {}, QVariantMap{{"urgency", QVariant::fromValue<uchar>(2)}}, -1);
        island.notes.endBanner();
        QTest::keyClick(island.window, Qt::Key_Space);

        // Chat's three are one line, beside Mail's and the critical one.
        QTRY_COMPARE(shown(island.window->contentItem(), "noteGroup"), 1);
        QTRY_COMPARE(shown(island.window->contentItem(), "note"), 2);
        const QVariantList rows = island.window->property("noteRows").toList();
        int group = -1;
        for (int i = 0; i < rows.size(); ++i)
            if (rows[i].toMap().value("kind") == "group")
                group = i;
        QVERIFY(group >= 0);
        QCOMPARE(rows[group].toMap().value("notes").toList().size(), 3);
        // Its icon: the app's, or the bell a note without one shows.
        auto *glyph = island.find("groupGlyph");
        QVERIFY(glyph && glyph->isVisible());
        QCOMPARE(glyph->property("text").toString(), QString(QChar(0xf0f3)));

        // Enter on it opens it: its three under it; again closes it.
        island.window->setProperty("selected", group);
        QTest::keyClick(island.window, Qt::Key_Return);
        QTRY_COMPARE(shown(island.window->contentItem(), "note"), 5);
        QTest::keyClick(island.window, Qt::Key_Return);
        QTRY_COMPARE(shown(island.window->contentItem(), "note"), 2);

        // Delete on it dismisses the three.
        QTest::keyClick(island.window, Qt::Key_Delete);
        QTRY_COMPARE(island.notes.list().size(), 2);
        QTRY_COMPARE(shown(island.window->contentItem(), "noteGroup"), 0);
    }

    void iconsOnlyShowAChangeAsABigIconInARing() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        QVERIFY(QDir(dir.path()).mkpath("plugins"));
        Backend backend(dir.path() + "/plugins", false);
        Surface surface;
        Notifications notes(dir.path() + "/state");
        QQmlApplicationEngine engine;
        Settings settings(dir.path() + "/config");
        settings.setIconSplash(true);
        Store store(dir.path() + "/plugins", QUrl::fromLocalFile(dir.path() + "/remote/"), false);
        Voice voice;
        Qml::expose({&translator, &theme, &backend, &surface, &notes, &settings, &store, &voice});
        engine.addImageProvider("ilha", notes.createImageProvider());
        engine.loadFromModule("Ilha", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *island = item(window->contentItem(), "island");
        auto *icon = item(window->contentItem(), "iconSplash");
        auto *ring = item(window->contentItem(), "iconSplashRing");
        auto *wide = item(window->contentItem(), "splash");
        QVERIFY(island && icon && ring && wide);
        backend.push("clock", R"({"text": "Sunday 6 December 12:00", "always": true})");

        // With a meter: a square island, the icon inside a ring.
        backend.push("battery", R"({"icon": "B", "text": "50%", "progress": 0.5, "splash": 5})");
        QTRY_VERIFY(window->property("iconSplashing").toBool());
        QTRY_VERIFY(icon->isVisible() && ring->isVisible());
        QTRY_VERIFY(!wide->isVisible());
        QTRY_VERIFY(qAbs(island->width() - 140) < 1 && qAbs(island->height() - 140) < 1);
        QVERIFY(island->property("radius").toReal() < 70);
        backend.endSplash();
        QTRY_VERIFY(!icon->isVisible());

        // Without one: the icon alone.
        backend.push("bluetooth", R"({"icon": "T", "text": "Bluetooth", "splash": 5})");
        QTRY_VERIFY(icon->isVisible());
        QVERIFY(!ring->isVisible());
        backend.endSplash();

        // Turned off, the wide splash is back.
        settings.setIconSplash(false);
        backend.push("battery", R"({"icon": "B", "text": "60%", "progress": 0.6, "splash": 5})");
        QTRY_VERIFY(wide->isVisible());
        QTRY_VERIFY(!icon->isVisible());
        QTRY_VERIFY(qAbs(island->width() - 380) < 1);
        backend.endSplash();

        // The accent border: the theme's accent, and back when turned off.
        auto borderColor = [island] {
            return qvariant_cast<QObject *>(island->property("border"))->property("color").value<QColor>();
        };
        settings.setAccentBorder(true);
        QTRY_COMPARE(borderColor(), theme.accent());
        settings.setAccentBorder(false);
        QTRY_VERIFY(borderColor() != theme.accent());
    }

    void hiddenItComesOutForAChangeOrTheTopEdge() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        QVERIFY(QDir(dir.path()).mkpath("plugins"));
        Backend backend(dir.path() + "/plugins", false);
        Surface surface;
        Notifications notes(dir.path() + "/state");
        QQmlApplicationEngine engine;
        Settings settings(dir.path() + "/config");
        settings.setHidden(true);
        Store store(dir.path() + "/plugins", QUrl::fromLocalFile(dir.path() + "/remote/"), false);
        Voice voice;
        Qml::expose({&translator, &theme, &backend, &surface, &notes, &settings, &store, &voice});
        engine.addImageProvider("ilha", notes.createImageProvider());
        engine.loadFromModule("Ilha", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *island = item(window->contentItem(), "island");
        QVERIFY(island);
        backend.push("clock", R"({"text": "12:00", "always": true})");

        // At rest: above the screen, and only the top edge takes the pointer.
        QTRY_VERIFY(window->property("tucked").toBool());
        QTRY_VERIFY(island->y() + island->height() <= 0);
        QTRY_COMPARE(window->mask().boundingRect().height(), 4);

        // A splash (the charger going in) brings it down, then it goes back.
        // Long enough that a slow machine still sees it come down all the way.
        backend.push("battery", R"({"text": "50%", "splash": 4})");
        QTRY_VERIFY(!window->property("tucked").toBool());
        QTRY_COMPARE_WITH_TIMEOUT(island->y(), 0.0, 3000);
        QTRY_VERIFY_WITH_TIMEOUT(window->property("tucked").toBool(), 10000);

        // The pointer at the top edge brings it down; gone, it goes back up.
        const int middle = window->width() / 2;
        QTest::mouseMove(window, QPoint(middle, 1));
        QTRY_VERIFY(window->property("peek").toBool());
        QTRY_COMPARE(island->y(), 0.0);
        QTest::mouseMove(window, QPoint(5, window->height() - 5));
        QTRY_VERIFY_WITH_TIMEOUT(window->property("tucked").toBool(), 3000);

        // With pressure, the pointer has to stay on the edge a while: passing
        // by doesn't bring it, resting there does.
        settings.setEdgePressure(500);
        QTest::mouseMove(window, QPoint(middle, 1));
        QTest::qWait(250);
        QVERIFY(!window->property("peek").toBool());
        QTest::mouseMove(window, QPoint(5, window->height() - 5));
        QTest::qWait(400);
        QVERIFY(!window->property("peek").toBool());
        QTest::mouseMove(window, QPoint(middle, 1));
        QTRY_VERIFY(window->property("peek").toBool());
        QTest::mouseMove(window, QPoint(5, window->height() - 5));
        QTRY_VERIFY_WITH_TIMEOUT(window->property("tucked").toBool(), 3000);

        // Never: the pointer resting on the edge doesn't bring it, and the edge
        // no longer takes the pointer; a change or a notification still does.
        settings.setEdgePressure(-1);
        QTRY_COMPARE(window->mask().boundingRect().height(), 1);
        QTest::mouseMove(window, QPoint(middle, 1));
        QTest::qWait(1200);
        QVERIFY(!window->property("peek").toBool());
        QVERIFY(window->property("tucked").toBool());
        QTest::mouseMove(window, QPoint(5, window->height() - 5)); // not under the island when it comes down
        backend.push("battery", R"({"text": "51%", "splash": 1})");
        QTRY_VERIFY(!window->property("tucked").toBool());
        QTRY_VERIFY_WITH_TIMEOUT(window->property("tucked").toBool(), 5000);
        const uint note = notes.notify("Chat", 0, "", "Ana", "Hello", {}, {}, -1);
        QTRY_VERIFY(!window->property("tucked").toBool());
        notes.dismiss(note);
        QTRY_VERIFY_WITH_TIMEOUT(window->property("tucked").toBool(), 5000);

        // Opened from the key binding, it offers only to come back: the
        // settings and the rest stay shut; Enter brings the island back.
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QTest::keyClick(window, Qt::Key_Space);
        QTRY_VERIFY(!window->property("tucked").toBool());
        auto *minimalView = item(window->contentItem(), "minimalView");
        QVERIFY(minimalView);
        QTRY_VERIFY(minimalView->isVisible());
        QTest::keyClick(window, Qt::Key_S);
        QVERIFY(!window->property("settingsOpen").toBool());
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(!settings.hidden());
        QCOMPARE(settings.edgePressure(), 500); // as it was before never
        QTRY_VERIFY(!minimalView->isVisible());
        QTest::keyClick(window, Qt::Key_Escape);
        settings.setHidden(true);
        QTRY_VERIFY_WITH_TIMEOUT(window->property("tucked").toBool(), 3000);

        // Speaking to the agent brings it down, over the rest, and it goes
        // back up when done.
        voice.preview("listening", 0.5);
        QTRY_VERIFY(!window->property("tucked").toBool());
        auto *voiceView = item(window->contentItem(), "voiceView");
        QVERIFY(voiceView);
        QTRY_VERIFY(voiceView->isVisible());
        QVERIFY(!window->property("expanded").toBool());
        voice.cancel();
        QTRY_VERIFY_WITH_TIMEOUT(window->property("tucked").toBool(), 3000);

        // Writing instead: the field takes the keys (S opens nothing), and
        // Enter sends what was written.
        const QString wrote = dir.path() + "/wrote";
        plugin(dir.path(), "prompt-fake", "printf '%s' \"$1\" > " + wrote.toUtf8());
        qputenv("ILHA_AGENT_PROMPT", (dir.path() + "/prompt-fake").toUtf8());
        voice.type();
        auto *field = item(window->contentItem(), "promptField");
        QVERIFY(field);
        QTRY_VERIFY(field->hasActiveFocus());
        for (const char key : {'s', 'i'})
            QTest::keyClick(window, key);
        QCOMPARE(field->property("text").toString(), QString("si"));
        // A long one scrolls: the island stays on the screen.
        field->setProperty("text", QString("word ").repeated(1200));
        QTest::qWait(1000);
        QVERIFY(island->height() < 400);
        field->setProperty("text", QString("si"));
        QVERIFY(!window->property("settingsOpen").toBool());
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(voice.state(), QString("sent"));
        QTRY_VERIFY(QFileInfo(wrote).size() == 2);
        voice.type();
        QTRY_VERIFY(field->hasActiveFocus());
        QCOMPARE(field->property("text").toString(), QString());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(voice.state(), QString("idle"));
        qunsetenv("ILHA_AGENT_PROMPT");
        QTRY_VERIFY_WITH_TIMEOUT(window->property("tucked").toBool(), 3000);

        // At the foot of the screen: it stands on the bottom of the window,
        // and hidden, waits below it.
        settings.setBottom(true);
        QTRY_VERIFY(island->y() >= window->height());
        settings.setHidden(false);
        QTRY_COMPARE(qRound(island->y() + island->height()), window->height());
        settings.setBottom(false);
        QTRY_COMPARE(qRound(island->y()), 0);
        settings.setHidden(true);
        QTRY_VERIFY_WITH_TIMEOUT(window->property("tucked").toBool(), 3000);
        settings.setEdgePressure(0);

        // Opened, it is out, whatever the setting; turned off, it stays.
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(!window->property("tucked").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(window->property("tucked").toBool());
        settings.setHidden(false);
        QVERIFY(!window->property("tucked").toBool());
        QTRY_COMPARE(island->y(), 0.0);
    }

    void windowLoadsAndAnswersTheKeyboard() {
        // A temp language and theme, so the test never depends on the desktop's.
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        QVERIFY(QDir(dir.path()).mkpath("plugins"));
        Backend backend(dir.path() + "/plugins", false);
        Surface surface;
        Notifications notes(dir.path() + "/state");

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        Settings settings(dir.path() + "/config");
        Store store(dir.path() + "/plugins", QUrl::fromLocalFile(dir.path() + "/remote/"), false);
        Voice voice;
        Qml::expose({&translator, &theme, &backend, &surface, &notes, &settings, &store, &voice});
        engine.addImageProvider("ilha", notes.createImageProvider());
        engine.loadFromModule("Ilha", "Main");
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->show();
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *island = item(window->contentItem(), "island");
        auto *headline = item(window->contentItem(), "headline");
        QVERIFY(island && headline);
        QCOMPARE(headline->property("text").toString(), QString("No plugins yet"));
        // Only the island takes the pointer.
        QTRY_VERIFY(!window->mask().isEmpty());
        QVERIFY(window->mask().boundingRect().width() < window->width());

        plugin(dir.path() + "/plugins", "echo",
               R"(echo '{"text": "ready", "priority": 1}'; while read -r line; do echo "got $line"; done)");
        backend.push("clock", R"({"text": "12:00", "priority": -10})");
        QTRY_COMPARE(headline->property("text").toString(), QString("ready"));

        // Closed, it has no icons of its own: the battery only if asked, and
        // a dot only while there are notifications.
        backend.push("battery", R"({"icon": "B", "text": "80%", "priority": -5})");
        auto *battery = item(window->contentItem(), "compactBattery");
        auto *dot = item(window->contentItem(), "noteDot");
        QVERIFY(battery && dot);
        QVERIFY(!battery->isVisible() && !dot->isVisible());
        settings.setCompactBattery(true);
        QTRY_VERIFY(battery->isVisible());
        QCOMPARE(battery->property("text").toString(), QString("B"));
        settings.setCompactBattery(false);
        QTRY_VERIFY(!battery->isVisible());
        backend.push("battery", ""); // An empty line hides it again.
        const uint dotted = notes.notify("Chat", 0, "", "Hi", "", {}, {}, -1);
        QTRY_VERIFY(dot->isVisible());
        notes.dismiss(dotted);
        QTRY_VERIFY(!dot->isVisible());

        // Space opens it, the arrows choose, Enter clicks.
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(window->property("expanded").toBool());
        QTRY_COMPARE(island->width(), 440.0);
        QTest::keyClick(window, Qt::Key_Down);
        QCOMPARE(window->property("selected").toInt(), 1);
        QTest::keyClick(window, Qt::Key_Up);
        QCOMPARE(window->property("selected").toInt(), 0);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(textOf(backend, "echo"), QString("got click"));
        QTest::keyClick(window, Qt::Key_Escape);
        QVERIFY(!window->property("expanded").toBool());

        // With the animations off, it opens and closes at once.
        QTRY_VERIFY(island->width() < 440);
        settings.setAnimationTime(0);
        QTest::keyClick(window, Qt::Key_Space);
        QCOMPARE(island->width(), 440.0);
        QTest::keyClick(window, Qt::Key_Escape);
        QVERIFY(island->width() < 440);
        settings.setAnimationTime(100);

        // A notification opens the island as a banner, whole, to show what it
        // is; Escape ends it, and it stays in the list, before the plugins.
        notes.notify("Chat", 0, "", "Ana", "Lunch?", {}, {}, -1);
        QTRY_VERIFY(window->property("expanded").toBool());
        QTRY_VERIFY(item(window->contentItem(), "note"));
        QVERIFY(item(window->contentItem(), "note")->property("open").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QVERIFY(!window->property("expanded").toBool());
        QCOMPARE(notes.list().size(), 1);
        QCOMPARE(window->property("rows").toList().size(), 3);
        // Delete dismisses the chosen one, D silences, C clears.
        QTest::keyClick(window, Qt::Key_Space);
        QCOMPARE(window->property("selected").toInt(), 0);
        QTest::keyClick(window, Qt::Key_Delete);
        QVERIFY(notes.list().isEmpty());
        QTest::keyClick(window, 'D');
        QVERIFY(notes.doNotDisturb());
        notes.notify("Chat", 0, "", "Quiet", "", {}, {}, -1);
        QCOMPARE(notes.banner(), 0u);
        QTest::keyClick(window, 'C');
        QVERIFY(notes.list().isEmpty());
        QTest::keyClick(window, Qt::Key_Escape);

        // A notification is one line until chosen; the arrows open it.
        notes.setDoNotDisturb(false);
        notes.notify("Chat", 0, "", "Long", "A body\nwith lines", {}, {}, -1);
        QTRY_VERIFY(item(window->contentItem(), "note"));
        QTest::keyClick(window, Qt::Key_Escape);
        QTest::keyClick(window, Qt::Key_Space);
        auto *note = item(window->contentItem(), "note");
        QVERIFY(note && !note->property("open").toBool());
        // The pointer resting on it opens it too, and leaving closes it.
        QTRY_VERIFY(note->width() > 0);
        const QPoint onNote = note->mapToScene(QPointF(note->width() / 2, 10)).toPoint();
        QTest::mouseMove(window, onNote);
        QTRY_VERIFY(note->property("open").toBool());
        QTest::mouseMove(window, QPoint(2, window->height() - 2));
        QTRY_VERIFY(!note->property("open").toBool());
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Up);
        QTRY_VERIFY(note->property("open").toBool());
        QTest::keyClick(window, 'C');
        QTest::keyClick(window, Qt::Key_Escape);

        // A tile with a panel opens it in place of the tiles; Escape steps back.
        const QString today = QDate::currentDate().toString("yyyy-MM-dd");
        backend.push("clock", QStringLiteral(R"({"text": "12:00", "priority": 50, "panel": "month", "marks": ["%1"]})").arg(today).toUtf8());
        QTest::keyClick(window, Qt::Key_Space);
        window->setProperty("selected", 0);
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(window->property("panelId").toString(), QString("clock"));
        QTRY_VERIFY(item(window->contentItem(), "month"));
        auto *monthName = item(window->contentItem(), "monthName");
        QVERIFY(monthName);
        // The day marked has its dot, and only that day.
        QTRY_COMPARE(shown(window->contentItem(), "monthMark"), 1);
        const QString thisMonth = monthName->property("text").toString();
        QTest::keyClick(window, Qt::Key_Right);
        QCOMPARE(window->property("monthOffset").toInt(), 1);
        QTRY_VERIFY(monthName->property("text").toString() != thisMonth);
        QTest::keyClick(window, Qt::Key_Escape);
        QCOMPARE(window->property("panelId").toString(), QString());
        QVERIFY(window->property("expanded").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QVERIFY(!window->property("expanded").toBool());

        // A splash makes the closed island big a moment; Escape ends it.
        backend.push("battery", R"({"text": "80%", "detail": "Charging", "progress": 0.8, "splash": 5})");
        QTRY_VERIFY(window->property("splashing").toBool());
        QTRY_COMPARE(island->width(), 380.0);
        QCOMPARE(item(window->contentItem(), "splashText")->property("text").toString(), QString("80%"));
        QTest::keyClick(window, Qt::Key_Escape);
        QVERIFY(!window->property("splashing").toBool());

        // Opened by the pointer resting on it, the settings keep it open once
        // used, and a list of choices that reaches past its edge doesn't close it.
        QTest::mouseMove(window, island->mapToScene(QPointF(island->width() / 2, 10)).toPoint());
        QTRY_VERIFY(window->property("expanded").toBool());
        QVERIFY(!window->property("pinned").toBool());
        auto *gear = item(window->contentItem(), "settingsButton");
        QVERIFY(gear);
        QTRY_VERIFY(gear->isVisible() && gear->width() > 0);
        QTest::qWait(1000); // done growing, so the gear is where it ends up
        QTest::mouseClick(window, Qt::LeftButton, {}, gear->mapToScene(QPointF(gear->width() / 2, gear->height() / 2)).toPoint());
        QTRY_VERIFY(window->property("settingsOpen").toBool());
        QVERIFY(window->property("pinned").toBool());
        // The groups come closed: a click on a title opens it.
        auto *group = item(window->contentItem(), "group_alerts");
        QVERIFY(group);
        QTRY_VERIFY(group->isVisible() && group->width() > 0);
        QTest::qWait(1000);
        QVERIFY(!item(window->contentItem(), "alertTime")->isVisible());
        QTest::mouseClick(window, Qt::LeftButton, {}, group->mapToScene(QPointF(group->width() / 2, group->height() / 2)).toPoint());
        auto *alertTime = item(window->contentItem(), "alertTime");
        QVERIFY(alertTime);
        QTRY_VERIFY(alertTime->isVisible() && alertTime->width() > 0);
        QTest::qWait(1000);
        // Far down the settings: scrolled to, as the wheel would.
        auto *scrolled = item(window->contentItem(), "list");
        scrolled->setProperty("contentY", scrolled->property("contentY").toReal() + alertTime->mapToScene(QPointF()).y() - 200);
        QTest::mouseClick(window, Qt::LeftButton, {}, alertTime->mapToScene(QPointF(alertTime->width() / 2, alertTime->height() / 2)).toPoint());
        QTRY_VERIFY(window->property("choosing").toBool());
        // The pointer leaves the island for the list: still open.
        QTest::mouseMove(window, QPoint(2, window->height() - 2));
        QTest::qWait(700);
        QVERIFY(window->property("expanded").toBool());
        QTest::keyClick(window, Qt::Key_Escape); // closes the list
        QTRY_VERIFY(!window->property("choosing").toBool());
        QVERIFY(window->property("expanded").toBool());
        window->setProperty("settingsOpen", false);
        QMetaObject::invokeMethod(window, "collapse");
        QTRY_VERIFY(!window->property("expanded").toBool());

        // The store, under the settings: Install puts a plugin in the folder,
        // and Escape goes back to the settings.
        QTest::keyClick(window, 'S');
        QTRY_VERIFY(window->property("settingsOpen").toBool());
        auto *storeButton = item(window->contentItem(), "storeButton");
        QVERIFY(storeButton);
        QTest::qWait(1000);
        // The settings are taller than the window: scrolled to their foot.
        auto *list = item(window->contentItem(), "list");
        QVERIFY(list);
        list->setProperty("contentY", std::max(0.0, list->property("contentHeight").toReal() - list->height()));
        QTest::qWait(100);
        QTest::mouseClick(window, Qt::LeftButton, {}, storeButton->mapToScene(QPointF(storeButton->width() / 2, storeButton->height() / 2)).toPoint());
        QTRY_VERIFY(window->property("storeOpen").toBool());
        QTRY_VERIFY(item(window->contentItem(), "storeView")->isVisible());
        const qsizetype before = store.installed().size();
        auto *install = item(window->contentItem(), "installButton");
        QVERIFY(install);
        QTest::qWait(1000);
        QTest::mouseClick(window, Qt::LeftButton, {}, install->mapToScene(QPointF(install->width() / 2, install->height() / 2)).toPoint());
        QTRY_COMPARE(store.installed().size(), before + 1);
        QTest::keyClick(window, Qt::Key_Escape);
        QVERIFY(!window->property("storeOpen").toBool());
        QVERIFY(window->property("settingsOpen").toBool());
        QMetaObject::invokeMethod(window, "collapse");

        auto *help = window->findChild<QObject *>("help");
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        // A Material popup animates out: `opened` drops at once, `visible` after.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(IlhaTests)
#include "ilha_tests.moc"
