#include "notifications.h"

#include <QDBusArgument>
#include <QDBusConnectionInterface>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>

namespace {

// A browser's web notification starts with the site it came from, on a line
// of its own and a blank line after it ("web.whatsapp.com\n\nHello"), which
// only repeats what the picture and title already say. Chromium writes it so
// when the server doesn't take hyperlinks; Firefox doesn't add it.
QString withoutOrigin(const QString &body) {
    static const QRegularExpression origin(
        R"(^\s*(?:https?://)?[A-Za-z0-9-]+(?:\.[A-Za-z0-9-]+)+(?::\d+)?/?\s*\n\s*\n)");
    const QRegularExpressionMatch match = origin.match(body);
    if (!match.hasMatch())
        return body;
    const QString rest = body.mid(match.capturedLength()).trimmed();
    return rest.isEmpty() ? body : rest;
}

const char *serviceName = "org.freedesktop.Notifications";
const char *objectPath = "/org/freedesktop/Notifications";

// The bounds Omarchy's daemon holds senders to.
constexpr int maxAppName = 256, maxSummary = 2048, maxBody = 32768;
constexpr int maxActions = 16, maxActionLabel = 256, maxArgument = 4096, maxImagePath = 1024;
constexpr int maxCommandActions = 3;
// What the list keeps; the oldest go first.
constexpr int maxKept = 50;
constexpr int bannerMs = 5000;

QString bounded(const QString &text, int max) { return text.left(max); }

bool hasControl(const QString &text) {
    static const QRegularExpression control("[\\x00-\\x1f\\x7f-\\x9f]");
    return text.contains(control);
}

// An app or icon name: letters, digits, and a few separators, nothing that
// could be a path or a pattern.
bool plainName(const QString &name) {
    static const QRegularExpression valid("^[A-Za-z0-9][A-Za-z0-9._+-]{0,127}$");
    return valid.match(name).hasMatch();
}

// A picture as a local file, refused where a read could block, never end, or
// turn up secrets (the kernel's and services' own files).
QString localImage(QString text) {
    if (text.size() > maxImagePath * 3)
        return {};
    if (text.startsWith("image://icon/"))
        text = text.mid(13);
    if (text.startsWith("file://", Qt::CaseInsensitive)) {
        const QUrl url(text);
        if (!url.isValid() || !url.isLocalFile() || url.hasQuery() || url.hasFragment())
            return {};
        text = url.toLocalFile();
    }
    if (text.isEmpty() || text.size() > maxImagePath || !text.startsWith('/') || hasControl(text))
        return {};
    const QStringList parts = text.mid(1).split('/');
    for (const QString &part : parts)
        if (part.isEmpty() || part == "." || part == "..")
            return {};
    static const QRegularExpression forbidden("^/(?:proc|sys|dev|run|var/run)(?:/|$)");
    if (forbidden.match(text).hasMatch())
        return {};
    return QUrl::fromLocalFile(text).toString();
}

// The image-data hint: (width, height, rowstride, has alpha, bits per
// sample, channels, bytes).
QImage decodeImageData(const QVariant &value) {
    if (value.userType() != qMetaTypeId<QDBusArgument>())
        return {};
    const QDBusArgument argument = value.value<QDBusArgument>();
    int width = 0, height = 0, stride = 0, bits = 0, channels = 0;
    bool alpha = false;
    QByteArray bytes;
    argument.beginStructure();
    argument >> width >> height >> stride >> alpha >> bits >> channels >> bytes;
    argument.endStructure();
    if (width < 1 || height < 1 || width > 1024 || height > 1024 || bits != 8)
        return {};
    if (channels != (alpha ? 4 : 3) || stride < width * channels)
        return {};
    if (bytes.size() < qsizetype(stride) * (height - 1) + qsizetype(width) * channels)
        return {};
    const QImage image(reinterpret_cast<const uchar *>(bytes.constData()), width, height, stride,
                       alpha ? QImage::Format_RGBA8888 : QImage::Format_RGB888);
    return image.copy();
}

// A picture file, read now: its sender may delete it (a browser's icon in a
// temporary folder) before the island gets to show it. Only an ordinary file
// of a sane size, never one a read could block on.
QImage readImageFile(const QString &url) {
    const QString path = QUrl(url).toLocalFile();
    const QFileInfo info(path);
    if (path.isEmpty() || !info.isFile() || info.size() > (8 << 20))
        return {};
    QImageReader reader(path);
    reader.setAutoTransform(true);
    const QSize size = reader.size();
    if (!size.isValid() || size.width() > 4096 || size.height() > 4096)
        return {};
    if (size.width() > 256 || size.height() > 256)
        reader.setScaledSize(size.scaled(256, 256, Qt::KeepAspectRatio));
    return reader.read();
}

QString glyphHint(const QVariant &value) {
    const QString text = value.toString();
    return text.isEmpty() || text.size() > 16 || hasControl(text) ? QString() : text;
}

} // namespace

QString Notifications::safeLocalImage(const QString &text) {
    return localImage(text);
}

QImage NotificationImages::requestImage(const QString &id, QSize *size, const QSize &requestedSize) {
    QImage image;
    if (id.startsWith("data/")) {
        QMutexLocker locker(&m_store->lock);
        // "data/<id>?<time>": the time only makes a replaced picture load again.
        image = m_store->images.value(id.mid(5).section('?', 0, 0).toUInt());
    } else if (id.startsWith("theme/")) {
        const QSize want = requestedSize.isValid() ? requestedSize : QSize(64, 64);
        image = QIcon::fromTheme(id.mid(6)).pixmap(want).toImage();
    }
    if (size)
        *size = image.size();
    if (requestedSize.isValid() && !image.isNull())
        image = image.scaled(requestedSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    return image;
}

Notifications::Notifications(const QString &stateDir, QObject *parent)
    : QObject(parent),
      m_stateDir(stateDir.isEmpty()
                     ? QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation) + "/ilha"
                     : stateDir),
      m_images(std::make_shared<NotificationImageStore>()) {
    m_dnd = QFile::exists(m_stateDir + "/dnd");
    m_bannerTimer.setSingleShot(true);
    connect(&m_bannerTimer, &QTimer::timeout, this, &Notifications::endBanner);
}

void Notifications::serve(QDBusConnection bus) {
    new NotificationsAdaptor(this);
    if (!bus.registerObject(objectPath, this)) {
        qWarning("ilha: can't export the notifications object on the session bus");
        return;
    }
    // A connection straight to a peer (a test's) has no names to take.
    if (!bus.interface()) {
        m_serving = true;
        emit servingChanged();
        return;
    }
    // Queued: while another daemon (Omarchy's own) has the name, the bus hands
    // it over the moment that one lets go.
    m_watcher.setConnection(bus);
    m_watcher.addWatchedService(serviceName);
    m_watcher.setWatchMode(QDBusServiceWatcher::WatchForOwnerChange);
    auto update = [this, bus] {
        const bool owned = bus.interface()->serviceOwner(serviceName).value() == bus.baseService();
        if (owned != m_serving) {
            m_serving = owned;
            emit servingChanged();
        }
    };
    connect(&m_watcher, &QDBusServiceWatcher::serviceOwnerChanged, this, update);
    bus.interface()->registerService(serviceName, QDBusConnectionInterface::QueueService,
                                     QDBusConnectionInterface::DontAllowReplacement);
    update();
}

Notifications::Entry *Notifications::find(uint id) {
    for (Entry &entry : m_entries)
        if (entry.id == id)
            return &entry;
    return nullptr;
}

QString Notifications::plainText(const QString &markup) {
    QString text = markup;
    static const QRegularExpression lineBreak("<br\\s*/?>", QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression tag("<[^>]*>");
    text.replace(lineBreak, "\n");
    text.remove(tag);
    static const QRegularExpression entity("&(#x[0-9a-fA-F]{1,6}|#[0-9]{1,7}|amp|lt|gt|quot|apos);");
    QString out;
    qsizetype last = 0;
    for (auto it = entity.globalMatch(text); it.hasNext();) {
        const auto match = it.next();
        out += text.mid(last, match.capturedStart() - last);
        const QString name = match.captured(1);
        char32_t code = 0;
        if (name == "amp") code = '&';
        else if (name == "lt") code = '<';
        else if (name == "gt") code = '>';
        else if (name == "quot") code = '"';
        else if (name == "apos") code = '\'';
        else if (name.startsWith("#x")) code = name.mid(2).toUInt(nullptr, 16);
        else code = name.mid(1).toUInt();
        // A NUL or a control character from an entity is dropped.
        if (code >= 0x20 && code != 0x7f && code <= 0x10FFFF && !(code >= 0xD800 && code <= 0xDFFF))
            out += QString::fromUcs4(&code, 1);
        last = match.capturedEnd();
    }
    out += text.mid(last);
    return out.trimmed();
}

// An argv as Omarchy's daemon accepts one: up to 32 strings, none with a
// NUL, and a program that isn't an option.
static QStringList argvFrom(const QJsonArray &array) {
    if (array.isEmpty() || array.size() > 32)
        return {};
    QStringList argv;
    for (const QJsonValue &word : array) {
        // A NUL can't travel in an argv: it would cut the argument short.
        if (!word.isString() || word.toString().size() > maxArgument || word.toString().contains(QChar(0)))
            return {};
        argv << word.toString();
    }
    if (argv.first().isEmpty() || argv.first().startsWith('-'))
        return {};
    return argv;
}

QStringList Notifications::execArgv(const QVariant &value) {
    const QByteArray text = value.toString().toUtf8();
    if (text.isEmpty() || text.size() > maxBody)
        return {};
    const QJsonDocument document = QJsonDocument::fromJson(text);
    return document.isArray() ? argvFrom(document.array()) : QStringList();
}

uint Notifications::notify(const QString &appName, uint replacesId, const QString &appIcon, const QString &summary,
                           const QString &body, const QStringList &actions, const QVariantMap &hints,
                           int expireTimeout) {
    Entry entry;
    entry.id = replacesId && find(replacesId) ? replacesId : m_nextId++;
    if (m_nextId == 0)
        m_nextId = 1;
    entry.appName = bounded(appName, maxAppName);
    entry.summary = plainText(bounded(summary, maxSummary));
    entry.body = withoutOrigin(plainText(bounded(body, maxBody)));
    entry.time = QDateTime::currentMSecsSinceEpoch();
    entry.critical = hints.value("urgency").toInt() == 2;
    // One that set its own time, or says it's transient, is gone after its
    // banner; the rest stay in the list until dismissed.
    entry.transient = hints.value("transient").toBool() || expireTimeout > 0;
    entry.sticky = hints.value("omarchy-sticky").toBool();
    entry.glyph = glyphHint(hints.value("omarchy-glyph"));

    const QString desktop = hints.value("desktop-entry").toString();
    entry.desktopEntry = plainName(desktop) ? desktop : (plainName(appName) ? appName : QString());

    // The picture: its pixels, then a file or theme icon it names.
    QImage pixels;
    for (const char *key : {"image-data", "image_data", "icon_data"}) {
        if (hints.contains(key)) {
            pixels = decodeImageData(hints.value(key));
            break;
        }
    }
    if (pixels.isNull()) {
        for (const QString &candidate : {hints.value("image-path").toString(), hints.value("image_path").toString(),
                                         appIcon, entry.desktopEntry}) {
            if (candidate.isEmpty())
                continue;
            if (candidate.startsWith('/') || candidate.startsWith("file:") || candidate.startsWith("image://icon/")) {
                entry.icon = localImage(candidate);
                // Read now if it can be; else it is named, to be loaded later.
                if (!entry.icon.isEmpty()) {
                    pixels = readImageFile(entry.icon);
                    if (!pixels.isNull())
                        break;
                }
            } else if (plainName(candidate) && QIcon::hasThemeIcon(candidate)) {
                entry.icon = "image://ilha/theme/" + candidate;
            }
            if (!entry.icon.isEmpty())
                break;
        }
    }
    {
        QMutexLocker locker(&m_images->lock);
        if (!pixels.isNull())
            m_images->images.insert(entry.id, pixels);
        else
            m_images->images.remove(entry.id);
    }
    // The time makes a replaced picture load again.
    if (!pixels.isNull())
        entry.icon = QString("image://ilha/data/%1?%2").arg(entry.id).arg(entry.time);

    // The sender's own actions, in pairs; "default" is the click.
    for (int i = 0; i + 1 < actions.size() && entry.actionKeys.size() < maxActions; i += 2) {
        const QString key = bounded(actions[i], maxActionLabel);
        const QString label = plainText(bounded(actions[i + 1], maxActionLabel));
        if (key.isEmpty())
            continue;
        entry.actionKeys << key;
        entry.actionLabels << (key == "default" ? QString() : label);
    }
    // Omarchy's: a command to click, and buttons that run commands.
    entry.clickArgv = execArgv(hints.value("omarchy-exec-argv"));
    const QJsonDocument buttons = QJsonDocument::fromJson(hints.value("omarchy-actions").toString().toUtf8());
    if (buttons.isArray() && buttons.array().size() <= maxCommandActions) {
        for (const QJsonValue &button : buttons.array()) {
            const QString label = button.toObject().value("label").toString().left(maxActionLabel).trimmed();
            const QStringList argv = argvFrom(button.toObject().value("argv").toArray());
            if (label.isEmpty() || argv.isEmpty()) {
                entry.commandLabels.clear();
                entry.commandArgvs.clear();
                break;
            }
            entry.commandLabels << label;
            entry.commandArgvs << argv;
        }
    }

    for (qsizetype i = 0; i < m_entries.size(); ++i) {
        if (m_entries[i].id == entry.id) {
            m_entries.removeAt(i);
            break;
        }
    }
    m_entries.prepend(entry);
    while (m_entries.size() > maxKept) {
        const uint gone = m_entries.takeLast().id;
        QMutexLocker locker(&m_images->lock);
        m_images->images.remove(gone);
    }
    emit changed();

    // How long it shows as a banner: until dismissed when critical or sticky
    // (or asked for with 0), else what it asked for, else five seconds.
    const bool untilDismissed = entry.critical || entry.sticky || expireTimeout == 0;
    const int duration = untilDismissed ? 0 : (expireTimeout > 0 ? expireTimeout : bannerMs);
    if (!m_dnd || entry.critical)
        showBanner(entry.id, duration);
    else if (entry.transient)
        // Silenced and not worth keeping: closed at once, as if it expired.
        QTimer::singleShot(0, this, [this, id = entry.id] { close(id, Expired); });
    return entry.id;
}

void Notifications::showBanner(uint id, int timeout) {
    m_banner = id;
    if (timeout > 0)
        m_bannerTimer.start(timeout);
    else
        m_bannerTimer.stop();
    emit bannerChanged();
}

void Notifications::endBanner() {
    if (!m_banner)
        return;
    const uint id = m_banner;
    m_banner = 0;
    m_bannerTimer.stop();
    emit bannerChanged();
    if (Entry *entry = find(id); entry && entry->transient)
        close(id, Expired);
}

void Notifications::close(uint id, CloseReason reason) {
    bool found = false;
    for (qsizetype i = 0; i < m_entries.size(); ++i) {
        if (m_entries[i].id == id) {
            m_entries.removeAt(i);
            found = true;
            break;
        }
    }
    if (!found)
        return;
    {
        QMutexLocker locker(&m_images->lock);
        m_images->images.remove(id);
    }
    if (m_banner == id) {
        m_banner = 0;
        m_bannerTimer.stop();
        emit bannerChanged();
    }
    emit changed();
    emit notificationClosed(id, reason);
}

void Notifications::activate(uint id) {
    Entry *entry = find(id);
    if (!entry)
        return;
    if (entry->actionKeys.contains("default"))
        emit actionInvoked(id, "default");
    else if (!entry->clickArgv.isEmpty())
        QProcess::startDetached(entry->clickArgv.first(), entry->clickArgv.mid(1));
    else
        focusSender(*entry);
    close(id, Dismissed);
}

void Notifications::press(uint id, int button) {
    Entry *entry = find(id);
    if (!entry || button < 0)
        return;
    QStringList keys;
    for (qsizetype i = 0; i < entry->actionKeys.size(); ++i)
        if (entry->actionKeys[i] != "default")
            keys << entry->actionKeys[i];
    if (button < keys.size()) {
        emit actionInvoked(id, keys[button]);
    } else if (button - keys.size() < entry->commandArgvs.size()) {
        const QStringList &argv = entry->commandArgvs[button - keys.size()];
        QProcess::startDetached(argv.first(), argv.mid(1));
    } else {
        return;
    }
    close(id, Dismissed);
}

void Notifications::focusSender(const Entry &entry) {
    // The window of the app that sent it, matched by its class; the name was
    // held to plain characters, so it can't be a pattern of its own.
    if (entry.desktopEntry.isEmpty())
        return;
    QString name = entry.desktopEntry;
    name.replace('.', "\\.").replace('+', "\\+");
    QProcess::startDetached("hyprctl", {"dispatch", "focuswindow", "class:(?i)^" + name + "$"});
}

void Notifications::dismissAll() {
    const QList<Entry> entries = m_entries;
    for (const Entry &entry : entries)
        close(entry.id, Dismissed);
}

bool Notifications::act() {
    if (m_entries.isEmpty())
        return false;
    activate(m_entries.first().id);
    return true;
}

bool Notifications::dismissNewest() {
    if (m_entries.isEmpty())
        return false;
    close(m_entries.first().id, Dismissed);
    return true;
}

void Notifications::setDoNotDisturb(bool on) {
    if (on == m_dnd)
        return;
    m_dnd = on;
    saveDoNotDisturb();
    // Going quiet takes the banner away too, unless it's critical.
    if (on && m_banner)
        if (Entry *entry = find(m_banner); entry && !entry->critical)
            endBanner();
    emit doNotDisturbChanged();
}

void Notifications::saveDoNotDisturb() const {
    QDir().mkpath(m_stateDir);
    if (m_dnd) {
        QFile file(m_stateDir + "/dnd");
        if (!file.open(QIODevice::WriteOnly))
            qWarning("ilha: can't keep Do Not Disturb in %s", qPrintable(m_stateDir));
    } else {
        QFile::remove(m_stateDir + "/dnd");
    }
}

QVariantMap Notifications::describe(const Entry &entry) const {
    QVariantMap item;
    item["id"] = entry.id;
    item["appName"] = entry.appName;
    item["summary"] = entry.summary;
    item["body"] = entry.body;
    item["icon"] = entry.icon;
    item["glyph"] = entry.glyph;
    item["critical"] = entry.critical;
    item["time"] = QDateTime::fromMSecsSinceEpoch(entry.time);
    QStringList buttons;
    for (const QString &label : entry.actionLabels)
        if (!label.isEmpty())
            buttons << label;
    buttons << entry.commandLabels;
    item["buttons"] = buttons;
    return item;
}

QVariantList Notifications::list() const {
    QVariantList list;
    for (const Entry &entry : m_entries)
        list << describe(entry);
    return list;
}

NotificationsAdaptor::NotificationsAdaptor(Notifications *parent)
    : QDBusAbstractAdaptor(parent), m_notifications(parent) {
    connect(parent, &Notifications::notificationClosed, this, &NotificationsAdaptor::NotificationClosed);
    connect(parent, &Notifications::actionInvoked, this, &NotificationsAdaptor::ActionInvoked);
}

QStringList NotificationsAdaptor::GetCapabilities() {
    // Markup is taken and shown as plain text, so senders escape what they send.
    return {"body", "body-markup", "actions", "icon-static", "persistence"};
}

uint NotificationsAdaptor::Notify(const QString &app_name, uint replaces_id, const QString &app_icon,
                                  const QString &summary, const QString &body, const QStringList &actions,
                                  const QVariantMap &hints, int expire_timeout) {
    return m_notifications->notify(app_name, replaces_id, app_icon, summary, body, actions, hints, expire_timeout);
}

void NotificationsAdaptor::CloseNotification(uint id) {
    m_notifications->close(id, Notifications::Closed);
}

QString NotificationsAdaptor::GetServerInformation(QString &vendor, QString &version, QString &spec_version) {
    vendor = "Omarchy";
    version = "0.2.0";
    spec_version = "1.2";
    return "Ilha";
}
