#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QString>
#include <QTimer>
#include <QVariantList>

class QAudioDevice;
class QAudioSource;
class QIODevice;

// Speaking to the favorite coding agent: F9 (`ilha voice toggle`) listens,
// a pause or F9 again ends it, and what was said is written down and sent
// to the default agent as its prompt (omarchy-agent-prompt).
//
// The microphone is read here, so the island can follow how loud it is
// (level). What was said is written down by a transcriber, a program given
// a 16 kHz mono WAV that prints the text: ILHA_TRANSCRIBE when set, or else
// whisper.cpp's whisper-cli with a model in ~/.local/share/ilha/whisper.
// The prompt goes to ILHA_AGENT_PROMPT when set (for the tests), or else to
// omarchy-agent-prompt, as one argument.
class Voice : public QObject {
    Q_OBJECT
    // "idle", "listening", "transcribing", "sent" (a moment, with the text),
    // or "failed" (a moment, with why in text).
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    // How loud the microphone is, 0 to 1, smoothed, while listening.
    Q_PROPERTY(double level READ level NOTIFY levelChanged)
    Q_PROPERTY(QString text READ text NOTIFY stateChanged)
    // A voice is coming in, over the microphone's own quiet, now.
    Q_PROPERTY(bool speaking READ speaking NOTIFY speakingChanged)
    Q_PROPERTY(bool active READ active NOTIFY stateChanged)
    // The coding agents installed here, to send to: [{id, name}], as Omarchy
    // names them; filled by findAgents().
    Q_PROPERTY(QVariantList agents READ agents NOTIFY agentsChanged)

public:
    explicit Voice(QObject *parent = nullptr);
    ~Voice() override;

    QString state() const { return m_state; }
    double level() const { return m_level; }
    QString text() const { return m_text; }
    bool speaking() const { return m_speaking; }
    QVariantList agents() const { return m_agents; }
    // Where what is said goes: "" for the favorite, or an agent's id.
    void setAgent(const QString &agent) { m_agent = agent; }
    // What is said goes to the field first, to be fixed and sent.
    void setReview(bool on) { m_review = on; }
    Q_INVOKABLE void findAgents();
    // The program and its arguments that open the agent with the prompt.
    static QStringList promptCommand(const QString &agent, const QString &said);
    bool active() const { return m_state != QLatin1String("idle"); }

    // Listening: ends it and sends what was said. Otherwise: starts.
    Q_INVOKABLE void toggle();
    Q_INVOKABLE void start();
    Q_INVOKABLE void finish();
    // A field to write the prompt instead ("typing"); again, it closes.
    Q_INVOKABLE void type();
    // What was written, sent to the agent as what is said is.
    Q_INVOKABLE void send(const QString &text);
    // Escape or a click away: nothing is sent.
    Q_INVOKABLE void cancel();

    // What was recorded, as 16-bit 16 kHz mono samples: written down and
    // sent, if there is speech in it. The tests give it their own.
    void transcribe(const QByteArray &pcm);
    // What the microphone just gave, 16-bit 16 kHz mono: is it a voice, and
    // how loud. The tests give it their own.
    void hear(const QByteArray &chunk);

    // The transcriber's output made a prompt: one line, without whisper's
    // marks ([BLANK_AUDIO], (música)) and the captions it invents on silence.
    static QString clean(const QString &output);

    // The samples without the quiet before and after speaking, but for a
    // little of it either side: less for whisper to read.
    static QByteArray trim(const QByteArray &pcm, double speechLevel = 0.02);

    // A state to look at, without a microphone (`omarchy agent look app`
    // with OMARCHY_LOOK_VOICE): listening at a level, or done with a text.
    void preview(const QString &state, double level, const QString &text = {});

signals:
    void stateChanged();
    void levelChanged();
    void speakingChanged();
    void agentsChanged();

private:
    void setState(const QString &state, const QString &text = {});
    void fail(const QString &why);
    void deliver(const QString &prompt);
    void read();
    void stopRecording();
    void record(const QAudioDevice &device);
    // The sound playing, a little quieter while it listens, and back.
    void duck();
    void unduck();
    double threshold() const;
    QStringList transcriber(const QString &wav, double seconds, QString *program) const;

    QString m_state = QStringLiteral("idle");
    QString m_text;
    double m_level = 0;
    QAudioSource *m_source = nullptr;
    QPointer<QIODevice> m_input;
    QByteArray m_pcm;
    QElapsedTimer m_started;
    qint64 m_speech = 0; // ms of speech heard
    qint64 m_lastSpeech = -1; // when, in ms since it started
    double m_quiet = -1; // how loud the quiet is, learnt as it listens
    bool m_speaking = false;
    QString m_agent;
    bool m_review = false;
    QVariantList m_agents;
    int m_finding = 0; // agents still being asked about
    QPointer<QProcess> m_echo; // the echo canceller, while music plays
    QTimer m_echoWait;
    QElapsedTimer m_echoWaited;
    double m_ducked = -1; // the volume before, while turned down
    double m_duckedTo = -1;
    QPointer<QProcess> m_transcriber;
    QString m_wav;
    QTimer m_settle; // sent or failed goes back to idle
    QTimer m_watch; // the pause after speaking, and the longest it listens
};
