#include "voice.h"

#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioSource>
#include <QDir>
#include <QFile>
#include <QMediaDevices>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QThread>
#include <QtEndian>

#include <algorithm>
#include <cmath>

namespace {

constexpr int rate = 16000;
// Louder than this, as a share of full scale, is speech.
constexpr double speechLevel = 0.02;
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

bool muted() {
    QProcess pactl;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("LC_ALL", "C");
    pactl.setProcessEnvironment(env);
    pactl.start("pactl", {"get-source-mute", "@DEFAULT_SOURCE@"});
    if (!pactl.waitForFinished(800))
        return false;
    return pactl.readAllStandardOutput().contains("yes");
}

} // namespace

Voice::Voice(QObject *parent) : QObject(parent) {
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
    if (muted()) {
        fail(tr("The microphone is muted"));
        return;
    }
    const QAudioDevice device = QMediaDevices::defaultAudioInput();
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
    m_pcm.clear();
    m_speech = 0;
    m_lastSpeech = -1;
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
    const QByteArray chunk = m_input->readAll();
    if (chunk.size() < 2)
        return;
    m_pcm += chunk;
    const auto *samples = reinterpret_cast<const qint16 *>(chunk.constData());
    const qsizetype count = chunk.size() / 2;
    double sum = 0;
    for (qsizetype i = 0; i < count; ++i)
        sum += double(samples[i]) * samples[i];
    const double rms = std::sqrt(sum / count) / 32768.0;
    if (rms > speechLevel) {
        m_speech += count * 1000 / rate;
        m_lastSpeech = m_started.elapsed();
    }
    // As loud as it sounds: -50 dB is nothing, -10 dB all of it. Up at once,
    // down gently, so the island breathes with the voice.
    const double target = std::clamp((20 * std::log10(std::max(rms, 1e-6)) + 50) / 40, 0.0, 1.0);
    m_level = target > m_level ? target : m_level * 0.75 + target * 0.25;
    emit levelChanged();
}

void Voice::stopRecording() {
    m_watch.stop();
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
    transcribe(trim(m_pcm));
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
    for (const QString &path : {home + "/.local/bin/whisper-cli", home + "/.local/src/whisper.cpp/build/bin/whisper-cli"})
        if (program->isEmpty() && QFileInfo(path).isExecutable())
            *program = path;
    const QFileInfoList models =
        QDir(home + "/.local/share/ilha/whisper").entryInfoList({"ggml-*.bin"}, QDir::Files, QDir::Name);
    if (program->isEmpty() || models.isEmpty()) {
        program->clear();
        return {};
    }
    return {"-m", models.constFirst().filePath(), "-f", wavPath, "-l", language(), "-nt", "-np",
            "-t", QString::number(std::max(1, QThread::idealThreadCount())),
            // Whisper reads 30 seconds whatever was said; told how long it
            // was (50 frames a second, and some to spare), it reads only that,
            // in a fraction of the time.
            "-ac", QString::number(std::clamp(int(std::ceil(seconds * 50)) + 96, 256, 1500))};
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
        const QString given = qEnvironmentVariable("ILHA_AGENT_PROMPT");
        QStringList command = QProcess::splitCommand(given.isEmpty() ? QStringLiteral("omarchy-agent-prompt") : given);
        const QString program = command.takeFirst();
        // One argument, as said: never through a shell.
        if (!QProcess::startDetached(program, command << said)) {
            fail(tr("Couldn't open the agent"));
            return;
        }
        setState("sent", said);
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
    emit stateChanged();
}

QByteArray Voice::trim(const QByteArray &pcm) {
    const auto *samples = reinterpret_cast<const qint16 *>(pcm.constData());
    const qsizetype count = pcm.size() / 2;
    const qsizetype window = rate / 50; // 20 ms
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
