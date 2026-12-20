#include "voice.h"

#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioSource>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QMediaDevices>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QThread>
#include <QtEndian>

#include <algorithm>
#include <memory>
#include <cmath>
#include <csignal>
#include <sys/prctl.h>

namespace {

constexpr int rate = 16000;
// Speech is this much louder than the quiet the microphone hears (its hiss,
// a fan), which it learns as it listens: 9 dB. Never under this, as a share
// of full scale, so a silent line isn't speech.
constexpr double overQuiet = 2.8;
constexpr double leastLevel = 0.004;
constexpr qsizetype window = rate / 50; // 20 ms
constexpr qint64 pauseMs = 1500; // after speaking, this quiet ends it
constexpr qint64 nothingMs = 8000; // nothing said this long: it gives up
constexpr qint64 longestMs = 60000;
constexpr qint64 leastSpeechMs = 250;

QString runtimeDir() {
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    return dir.isEmpty() ? QDir::tempPath() : dir;
}

// The samples as a WAV file whisper reads: 16-bit, 16 kHz, mono.
QByteArray wav(const QByteArray &pcm) {
    QByteArray out;
    auto u32 = [&out](quint32 v) { char b[4]; qToLittleEndian(v, b); out.append(b, 4); };
    auto u16 = [&out](quint16 v) { char b[2]; qToLittleEndian(v, b); out.append(b, 2); };
    out += "RIFF";
    u32(quint32(36 + pcm.size()));
    out += "WAVEfmt ";
    u32(16);
    u16(1); // PCM
    u16(1); // mono
    u32(rate);
    u32(rate * 2);
    u16(2);
    u16(16);
    out += "data";
    u32(quint32(pcm.size()));
    out += pcm;
    return out;
}

// The language Omarchy speaks, as whisper names it.
QString language() {
    QFile file(QDir::homePath() + "/.config/omarchy/language");
    const QString code = file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readLine()).trimmed() : QString();
    if (code.startsWith("pt"))
        return "pt";
    if (code.startsWith("da"))
        return "da";
    if (code.startsWith("en"))
        return "en";
    return "auto";
}

QByteArray run(const QString &program, const QStringList &args) {
    QProcess process;
    process.start(program, args);
    if (!process.waitForFinished(800))
        return {};
    return process.readAllStandardOutput();
}

// A device's volume from `wpctl get-volume` ("Volume: 0.40 [MUTED]"), or -1.
double volumeOf(const QByteArray &out) {
    bool number = false;
    const double volume = out.simplified().split(' ').value(1).toDouble(&number);
    return number ? volume : -1;
}

// Something is playing: a stream going to a speaker.
bool playing() {
    return !run("pactl", {"list", "short", "sink-inputs"}).trimmed().isEmpty();
}

QString duckFile() { return runtimeDir() + "/ilha-voice-volume"; }

// The microphone, cleaned as calls clean it: PipeWire's echo canceller
// (WebRTC's) takes out what the speakers play, on their monitor, and the
// hiss, a fan and the keys being typed on, and evens out how loud the voice
// is. A source of its own, in a pipewire of its own, there only while it
// listens.
const char *echoConf = R"(context.properties = { log.level = 0 }
context.spa-libs = { audio.convert.* = audioconvert/libspa-audioconvert support.* = support/libspa-support }
context.modules = [
  { name = libpipewire-module-rt flags = [ ifexists nofail ] }
  { name = libpipewire-module-protocol-native }
  { name = libpipewire-module-client-node }
  { name = libpipewire-module-adapter }
  { name = libpipewire-module-echo-cancel
    args = {
      library.name = aec/libspa-aec-webrtc
      monitor.mode = true
      aec.args = {
        webrtc.noise_suppression = true
        webrtc.high_pass_filter = true
        webrtc.gain_control = true
        webrtc.transient_suppression = true
      }
      capture.props = { node.name = "ilha_voice_aec_capture" node.passive = true }
      source.props = { node.name = "ilha_voice_aec" node.description = "Ilha voice" media.class = Audio/Source }
    }
  }
]
)";

// "muted", "silent" (its volume at nothing), or "" when it can hear.
QString deaf() {
    const QByteArray out = run("wpctl", {"get-volume", "@DEFAULT_AUDIO_SOURCE@"});
    if (out.contains("MUTED"))
        return "muted";
    const double volume = volumeOf(out);
    return volume >= 0 && volume < 0.01 ? "silent" : QString();
}

} // namespace

Voice::Voice(QObject *parent) : QObject(parent) {
    // The island went away while it had turned the sound down: back up.
    if (QFile file(duckFile()); file.open(QIODevice::ReadOnly)) {
        const double was = file.readAll().trimmed().toDouble();
        if (was > 0)
            run("wpctl", {"set-volume", "@DEFAULT_AUDIO_SINK@", QString::number(was, 'f', 2)});
        file.remove();
    }
    m_echoWait.setInterval(50);
    connect(&m_echoWait, &QTimer::timeout, this, [this] {
        for (const QAudioDevice &device : QMediaDevices::audioInputs())
            if (device.id() == "ilha_voice_aec") {
                m_echoWait.stop();
                record(device);
                return;
            }
        // Not there in time: the microphone as it is.
        if (m_echoWaited.elapsed() > 1500) {
            m_echoWait.stop();
            record(QMediaDevices::defaultAudioInput());
        }
    });
    m_settle.setSingleShot(true);
    connect(&m_settle, &QTimer::timeout, this, [this] { setState("idle"); });
    m_watch.setInterval(100);
    connect(&m_watch, &QTimer::timeout, this, [this] {
        const qint64 now = m_started.elapsed();
        if (m_lastSpeech >= 0 && m_speech >= leastSpeechMs && now - m_lastSpeech > pauseMs)
            finish();
        else if (m_lastSpeech < 0 && now > nothingMs)
            fail(tr("Didn't hear anything"));
        else if (now > longestMs)
            finish();
    });
}

Voice::~Voice() {
    stopRecording();
    if (m_transcriber)
        m_transcriber->kill();
    if (!m_wav.isEmpty())
        QFile::remove(m_wav);
}

void Voice::setState(const QString &state, const QString &text) {
    if (state == m_state && text == m_text)
        return;
    m_state = state;
    m_text = text;
    if (state == "sent" || state == "failed")
        m_settle.start(state == "sent" ? 2500 : 3000);
    else
        m_settle.stop();
    if (state != "listening" && m_level != 0) {
        m_level = 0;
        emit levelChanged();
    }
    if (state != "listening" && m_speaking) {
        m_speaking = false;
        emit speakingChanged();
    }
    emit stateChanged();
}

void Voice::fail(const QString &why) {
    stopRecording();
    setState("failed", why);
}

void Voice::toggle() {
    if (m_state == "listening")
        finish();
    else if (m_state != "transcribing")
        start();
}

void Voice::start() {
    if (m_state == "listening" || m_state == "transcribing")
        return;
    if (const QString why = deaf(); why == "muted") {
        fail(tr("The microphone is muted"));
        return;
    } else if (why == "silent") {
        fail(tr("The microphone's volume is at 0%"));
        return;
    }
    m_pcm.clear();
    m_speech = 0;
    m_lastSpeech = -1;
    m_quiet = -1;
    m_speaking = false;
    // Music playing: a little quieter while it listens.
    if (playing())
        duck();
    // The microphone cleaned, if its source comes in time.
    if (!QStandardPaths::findExecutable("pipewire").isEmpty()) {
        auto *echo = new QProcess(this);
        m_echo = echo;
        echo->setChildProcessModifier([] { prctl(PR_SET_PDEATHSIG, SIGTERM); });
        echo->setProcessChannelMode(QProcess::ForwardedErrorChannel);
        const QString conf = runtimeDir() + "/ilha-voice-echo.conf";
        if (QFile file(conf); file.open(QIODevice::WriteOnly))
            file.write(echoConf);
        echo->start("pipewire", {"-c", conf});
        m_echoWaited.start();
        m_echoWait.start();
        setState("listening");
        return;
    }
    record(QMediaDevices::defaultAudioInput());
}

void Voice::record(const QAudioDevice &device) {
    if (device.isNull()) {
        fail(tr("No microphone"));
        return;
    }
    QAudioFormat format;
    format.setSampleRate(rate);
    format.setChannelCount(1);
    format.setSampleFormat(QAudioFormat::Int16);
    if (!device.isFormatSupported(format)) {
        fail(tr("The microphone can't record speech"));
        return;
    }
    m_source = new QAudioSource(device, format, this);
    m_source->setBufferSize(rate / 10 * 2); // a tenth of a second
    m_input = m_source->start();
    if (!m_input) {
        delete m_source;
        m_source = nullptr;
        fail(tr("No microphone"));
        return;
    }
    connect(m_input, &QIODevice::readyRead, this, &Voice::read);
    m_started.start();
    m_watch.start();
    setState("listening");
}

void Voice::read() {
    if (!m_input)
        return;
    hear(m_input->readAll());
}

void Voice::hear(const QByteArray &chunk) {
    if (chunk.size() < 2)
        return;
    if (!m_started.isValid())
        m_started.start();
    m_pcm += chunk;
    const auto *samples = reinterpret_cast<const qint16 *>(chunk.constData());
    const qsizetype count = chunk.size() / 2;
    double loudest = 0;
    for (qsizetype from = 0; from < count; from += window) {
        const qsizetype to = std::min(count, from + window);
        double sum = 0;
        for (qsizetype i = from; i < to; ++i)
            sum += double(samples[i]) * samples[i];
        const double rms = std::sqrt(sum / double(to - from)) / 32768.0;
        loudest = std::max(loudest, rms);
        // The quiet: down at once to anything quieter, up only slowly, so
        // speaking doesn't become the quiet.
        if (m_quiet < 0)
            m_quiet = rms;
        else if (rms < m_quiet)
            m_quiet = m_quiet * 0.7 + rms * 0.3;
        else
            m_quiet += (rms - m_quiet) * 0.0015;
        if (rms > threshold()) {
            m_speech += (to - from) * 1000 / rate;
            m_lastSpeech = m_started.elapsed();
        }
    }
    // Speaking until a beat after the voice stops, so it doesn't flicker
    // between words.
    const bool speaking = m_lastSpeech >= 0 && m_started.elapsed() - m_lastSpeech < 350;
    // How far over the quiet it is: the quiet is nothing, 30 dB over it all
    // of it. Up at once, down gently, so the island breathes with the voice.
    const double over = 20 * std::log10(std::max(loudest, 1e-6) / std::max(m_quiet, 1e-6));
    const double target = std::clamp((over - 3) / 27, 0.0, 1.0);
    m_level = target > m_level ? target : m_level * 0.75 + target * 0.25;
    if (speaking != m_speaking) {
        m_speaking = speaking;
        emit speakingChanged();
    }
    emit levelChanged();
}

void Voice::stopRecording() {
    m_watch.stop();
    m_echoWait.stop();
    if (m_echo) {
        m_echo->terminate();
        connect(m_echo, &QProcess::finished, m_echo, &QObject::deleteLater);
        m_echo = nullptr;
    }
    unduck();
    if (m_source) {
        if (m_input)
            disconnect(m_input, nullptr, this, nullptr);
        m_source->stop();
        m_source->deleteLater();
        m_source = nullptr;
    }
    m_input = nullptr;
}

void Voice::finish() {
    if (m_state != "listening")
        return;
    read();
    const bool spoke = m_speech >= leastSpeechMs;
    stopRecording();
    if (!spoke) {
        fail(tr("Didn't hear anything"));
        return;
    }
    transcribe(trim(m_pcm, threshold()));
    m_pcm.clear();
}

void Voice::cancel() {
    stopRecording();
    m_pcm.clear();
    if (m_transcriber) {
        m_transcriber->disconnect(this);
        m_transcriber->kill();
        m_transcriber = nullptr;
    }
    setState("idle");
}

QStringList Voice::transcriber(const QString &wavPath, double seconds, QString *program) const {
    const QString given = qEnvironmentVariable("ILHA_TRANSCRIBE");
    if (!given.isEmpty()) {
        QStringList args = QProcess::splitCommand(given);
        *program = args.isEmpty() ? QString() : args.takeFirst();
        return args << wavPath;
    }
    const QString home = QDir::homePath();
    *program = QStandardPaths::findExecutable("whisper-cli");
    for (const QString &path : {home + "/.local/bin/whisper-cli", home + "/.local/src/whisper.cpp/build-vulkan/bin/whisper-cli",
                                 home + "/.local/src/whisper.cpp/build/bin/whisper-cli"})
        if (program->isEmpty() && QFileInfo(path).isExecutable())
            *program = path;
    const QFileInfoList models =
        QDir(home + "/.local/share/ilha/whisper").entryInfoList({"ggml-*.bin"}, QDir::Files, QDir::Name);
    if (program->isEmpty() || models.isEmpty()) {
        program->clear();
        return {};
    }
    // Silero's voice detection, when its model is there: whisper reads only
    // where someone speaks, and writes nothing for a noise.
    QStringList vad;
    const QFileInfoList detectors =
        QDir(home + "/.local/share/ilha/whisper/vad").entryInfoList({"ggml-silero-*.bin"}, QDir::Files, QDir::Name);
    if (!detectors.isEmpty())
        vad = {"--vad", "-vm", detectors.constLast().filePath()};
    return QStringList{"-m", models.constFirst().filePath(), "-f", wavPath, "-l", language(), "-nt", "-np",
            "-t", QString::number(std::max(1, QThread::idealThreadCount())),
            // Whisper reads 30 seconds whatever was said; told how long it
            // was (50 frames a second, and some to spare), it reads only that,
            // in a fraction of the time.
            "-ac", QString::number(std::clamp(int(std::ceil(seconds * 50)) + 96, 256, 1500))} + vad;
}

void Voice::transcribe(const QByteArray &pcm) {
    m_wav = runtimeDir() + "/ilha-voice.wav";
    QFile file(m_wav);
    if (!file.open(QIODevice::WriteOnly) || file.write(wav(pcm)) < 0) {
        fail(tr("Couldn't write down what was said"));
        return;
    }
    file.close();
    QFile::setPermissions(m_wav, QFile::ReadOwner | QFile::WriteOwner);
    QString program;
    const QStringList args = transcriber(m_wav, pcm.size() / 2.0 / rate, &program);
    if (program.isEmpty()) {
        QFile::remove(m_wav);
        fail(tr("No transcriber: install whisper.cpp (see the README)"));
        return;
    }
    auto *process = new QProcess(this);
    m_transcriber = process;
    process->setProcessChannelMode(QProcess::SeparateChannels);
    connect(process, &QProcess::finished, this, [this, process](int code, QProcess::ExitStatus status) {
        process->deleteLater();
        if (m_transcriber != process)
            return;
        m_transcriber = nullptr;
        QFile::remove(m_wav);
        if (status != QProcess::NormalExit || code != 0) {
            fail(tr("Couldn't write down what was said"));
            return;
        }
        const QString said = clean(QString::fromUtf8(process->readAllStandardOutput()));
        if (said.isEmpty()) {
            fail(tr("Didn't catch that"));
            return;
        }
        if (m_review)
            setState("typing", said);
        else
            deliver(said);
    });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart || m_transcriber != process)
            return;
        m_transcriber = nullptr;
        process->deleteLater();
        QFile::remove(m_wav);
        fail(tr("Couldn't write down what was said"));
    });
    // A transcriber that hangs doesn't keep the island waiting.
    QTimer::singleShot(90000, process, [process] { process->kill(); });
    setState("transcribing");
    process->start(program, args);
}

void Voice::deliver(const QString &prompt) {
    QStringList command = promptCommand(m_agent, prompt);
    const QString program = command.takeFirst();
    if (!QProcess::startDetached(program, command)) {
        fail(tr("Couldn't open the agent"));
        return;
    }
    setState("sent", prompt);
}

void Voice::type() {
    if (m_state == "typing") {
        cancel();
        return;
    }
    cancel(); // whatever was being heard or written down is dropped
    setState("typing");
}

void Voice::send(const QString &text) {
    const QString prompt = text.trimmed();
    if (m_state == "typing" && !prompt.isEmpty())
        deliver(prompt);
}

QString Voice::clean(const QString &output) {
    static const QRegularExpression marks(R"(\[[^\]]*\]|\([^)]*\)|\*[^*]*\*|♪)");
    static const QRegularExpression space(R"(\s+)");
    QString text = output;
    text.remove(marks);
    text = text.replace(space, " ").trimmed();
    // What whisper says over silence, learnt from subtitles: never a prompt.
    QString plain = text.toLower();
    plain.remove(QRegularExpression(R"([^\p{L}\p{N} .]+)"));
    plain = plain.trimmed();
    while (plain.endsWith('.'))
        plain.chop(1);
    static const QStringList invented = {
        "legendas pela comunidade amara.org", "obrigado por assistir", "obrigado", "obrigada", "tchau",
        "inscrevase no canal", "thank you for watching", "thanks for watching", "thank you", "you", "bye",
        "tak fordi du så med", "undertekster af amara.org fællesskabet",
    };
    if (plain.isEmpty() || plain.contains("amara.org") || invented.contains(plain))
        return {};
    return text;
}

void Voice::preview(const QString &state, double level, const QString &text) {
    m_level = level;
    emit levelChanged();
    m_state = state;
    m_text = text;
    m_speaking = state == "listening" && level > 0.3;
    emit speakingChanged();
    emit stateChanged();
}

double Voice::threshold() const {
    return std::max(leastLevel, std::max(m_quiet, 0.0) * overQuiet);
}

QByteArray Voice::trim(const QByteArray &pcm, double speechLevel) {
    const auto *samples = reinterpret_cast<const qint16 *>(pcm.constData());
    const qsizetype count = pcm.size() / 2;
    auto loud = [&](qsizetype from) {
        double sum = 0;
        const qsizetype to = std::min(count, from + window);
        for (qsizetype i = from; i < to; ++i)
            sum += double(samples[i]) * samples[i];
        return to > from && std::sqrt(sum / double(to - from)) / 32768.0 > speechLevel;
    };
    qsizetype first = 0;
    while (first < count && !loud(first))
        first += window;
    qsizetype last = count;
    while (last > first && !loud(std::max(first, last - window)))
        last -= window;
    if (first >= last)
        return pcm;
    const qsizetype pad = rate * 3 / 10; // 0.3 s either side
    first = std::max<qsizetype>(0, first - pad);
    last = std::min(count, last + pad);
    return pcm.mid(first * 2, (last - first) * 2);
}

void Voice::duck() {
    const double volume = volumeOf(run("wpctl", {"get-volume", "@DEFAULT_AUDIO_SINK@"}));
    if (volume <= 0)
        return;
    m_ducked = volume;
    m_duckedTo = std::round(volume * 40) / 100; // to 40% of what it was
    if (QFile file(duckFile()); file.open(QIODevice::WriteOnly))
        file.write(QByteArray::number(volume, 'f', 2));
    run("wpctl", {"set-volume", "@DEFAULT_AUDIO_SINK@", QString::number(m_duckedTo, 'f', 2)});
}

void Voice::unduck() {
    if (m_ducked < 0)
        return;
    // Only if no one changed it meanwhile.
    const double now = volumeOf(run("wpctl", {"get-volume", "@DEFAULT_AUDIO_SINK@"}));
    if (std::abs(now - m_duckedTo) < 0.015)
        run("wpctl", {"set-volume", "@DEFAULT_AUDIO_SINK@", QString::number(m_ducked, 'f', 2)});
    m_ducked = -1;
    QFile::remove(duckFile());
}

void Voice::findAgents() {
    if (m_finding > 0)
        return;
    // The agents Omarchy knows, from its own script: their ids from its
    // arguments line, their names from where it names them.
    const QString script = QStandardPaths::findExecutable("omarchy-default-agent");
    QFile file(script);
    if (script.isEmpty() || !file.open(QIODevice::ReadOnly))
        return;
    const QString text = QString::fromUtf8(file.readAll());
    const QString args = QRegularExpression(R"(^# omarchy:args=\[(.*)\]$)", QRegularExpression::MultilineOption)
                             .match(text).captured(1);
    QHash<QString, QString> names;
    static const QRegularExpression named(R"re(agent="([a-z0-9-]+)"; name="([^"]+)")re");
    for (auto it = named.globalMatch(text); it.hasNext();) {
        const auto match = it.next();
        names.insert(match.captured(1), match.captured(2));
    }
    const QStringList ids = args.split('|', Qt::SkipEmptyParts);
    auto found = std::make_shared<QHash<int, QVariantMap>>();
    m_finding = int(ids.size());
    // Whether each is installed, as the agents panel asks, all at once.
    for (int i = 0; i < ids.size(); ++i) {
        const QString id = ids[i].trimmed();
        auto *process = new QProcess(this);
        connect(process, &QProcess::finished, this, [this, process, found, i, id, names, count = ids.size()](int code) {
            process->deleteLater();
            if (code == 0 && QRegularExpression("^[a-z0-9-]+$").match(id).hasMatch())
                found->insert(i, QVariantMap{{"id", id}, {"name", names.value(id, id)}});
            if (--m_finding > 0)
                return;
            QVariantList agents;
            for (int j = 0; j < count; ++j)
                if (found->contains(j))
                    agents << found->value(j);
            m_agents = agents;
            emit agentsChanged();
        });
        connect(process, &QProcess::errorOccurred, process, [this, process](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) {
                --m_finding;
                process->deleteLater();
            }
        });
        process->start(script, {"--installed", id});
    }
}

QStringList Voice::promptCommand(const QString &agent, const QString &said) {
    const QString given = qEnvironmentVariable("ILHA_AGENT_PROMPT");
    QStringList command = !given.isEmpty() ? QProcess::splitCommand(given)
        : agent.isEmpty() ? QStringList{"omarchy-agent-prompt"}
        : QStringList{"omarchy-agent", "--agent", agent, "--prompt"};
    // What was said, as one argument: never through a shell.
    return command << said;
}
