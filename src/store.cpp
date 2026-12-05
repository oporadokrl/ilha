#include "store.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>

namespace {

constexpr qint64 maxCatalog = 256 * 1024;
constexpr qint64 maxPlugin = 512 * 1024;

// A plugin's id is its file name in the folder: nothing that could be a path.
bool validId(const QString &id) {
    static const QRegularExpression pattern("^[a-z0-9][a-z0-9-]{0,40}$");
    return pattern.match(id).hasMatch();
}

// Where in the repository its file is: plain relative path segments only.
bool validFile(const QString &file) {
    static const QRegularExpression pattern("^[A-Za-z0-9_-]+(/[A-Za-z0-9_.-]+)*$");
    return pattern.match(file).hasMatch() && !file.split('/').contains("..");
}

bool validHash(const QString &hash) {
    static const QRegularExpression pattern("^[0-9a-f]{64}$");
    return pattern.match(hash).hasMatch();
}

QVariantMap texts(const QJsonValue &value) {
    QVariantMap map;
    const QJsonObject object = value.toObject();
    for (auto it = object.begin(); it != object.end(); ++it)
        if (it.value().isString())
            map[it.key().left(10)] = it.value().toString().left(300);
    return map;
}

} // namespace

Store::Store(const QString &pluginDirectory, const QUrl &remote, bool useTrash, QObject *parent)
    : QObject(parent), m_directory(pluginDirectory), m_remote(remote), m_useTrash(useTrash) {
    QFile bundled(":/store/index.json");
    if (bundled.open(QIODevice::ReadOnly))
        readCatalog(bundled.readAll(), true);
    QDir().mkpath(m_directory);
    m_watcher.addPath(m_directory);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, &Store::scanFolder);
    scanFolder();
}

QUrl Store::defaultRemote() {
    return QUrl("https://raw.githubusercontent.com/oporadokrl/ilha/master/");
}

void Store::readCatalog(const QByteArray &json, bool bundled) {
    const QJsonArray plugins = QJsonDocument::fromJson(json).object().value("plugins").toArray();
    for (const QJsonValue &value : plugins) {
        const QJsonObject plugin = value.toObject();
        const QString id = plugin.value("id").toString();
        const QString file = plugin.value("file").toString();
        const QString hash = plugin.value("sha256").toString();
        if (!validId(id) || !validFile(file) || !validHash(hash))
            continue;
        // The island's own copy wins: it installs offline, and matches this build.
        if (std::any_of(m_catalog.cbegin(), m_catalog.cend(), [&id](const QVariantMap &entry) {
                return entry.value("id") == id;
            }))
            continue;
        m_catalog << QVariantMap{
            {"id", id},
            {"icon", plugin.value("icon").toString().left(8)},
            {"name", texts(plugin.value("name"))},
            {"description", texts(plugin.value("description"))},
            {"file", file},
            {"sha256", hash},
            {"size", plugin.value("size").toInteger(-1)},
            {"bundled", bundled && QFile::exists(":/examples/" + id)},
        };
    }
}

void Store::scanFolder() {
    QStringList found;
    const QFileInfoList files = QDir(m_directory).entryInfoList(QDir::Files | QDir::Executable, QDir::Name);
    for (const QFileInfo &file : files)
        found << file.fileName();
    if (found != m_installed) {
        m_installed = found;
        emit changed();
    }
}

QVariantMap Store::describe(const QString &id) const {
    for (const QVariantMap &entry : m_catalog)
        if (entry.value("id") == id)
            return entry;
    // Not in the catalog: one of the user's own.
    return {{"id", id}, {"icon", ""}, {"name", QVariantMap{{"en", id}}}, {"description", QVariantMap()},
            {"bundled", false}};
}

QVariantList Store::installed() const {
    QVariantList list;
    for (const QString &id : m_installed)
        list << describe(id);
    return list;
}

QVariantList Store::available() const {
    QVariantList list;
    for (const QVariantMap &entry : m_catalog)
        if (!m_installed.contains(entry.value("id").toString()))
            list << entry;
    return list;
}

void Store::refresh() {
    scanFolder();
    if (m_indexReply)
        return;
    QNetworkRequest request(m_remote.resolved(QUrl("store/index.json")));
    request.setHeader(QNetworkRequest::UserAgentHeader, "ilha");
    request.setTransferTimeout(15000);
    m_indexReply = m_network.get(request);
    QNetworkReply *reply = m_indexReply;
    connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 received, qint64) {
        if (received > maxCatalog)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (reply->error() == QNetworkReply::NoError) {
            readCatalog(reply->readAll(), false);
            if (m_problem == "offline")
                m_problem.clear();
        } else {
            m_problem = "offline";
        }
        emit changed();
    });
    emit changed();
}

void Store::install(const QString &id) {
    if (!m_busy.isEmpty() || !validId(id) || m_installed.contains(id))
        return;
    const QVariantMap entry = describe(id);
    if (!entry.contains("sha256"))
        return;
    m_problem.clear();
    if (entry.value("bundled").toBool()) {
        QFile file(":/examples/" + id);
        if (!file.open(QIODevice::ReadOnly))
            return fail("write");
        return finishInstall(id, file.readAll());
    }
    m_busy = id;
    QNetworkRequest request(m_remote.resolved(QUrl(entry.value("file").toString())));
    request.setHeader(QNetworkRequest::UserAgentHeader, "ilha");
    request.setTransferTimeout(20000);
    QNetworkReply *reply = m_network.get(request);
    connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 received, qint64) {
        if (received > maxPlugin)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, id] {
        reply->deleteLater();
        m_busy.clear();
        if (reply->error() != QNetworkReply::NoError)
            return fail("download");
        finishInstall(id, reply->readAll());
    });
    emit changed();
}

void Store::finishInstall(const QString &id, const QByteArray &data) {
    const QVariantMap entry = describe(id);
    // What the catalog says it is, byte for byte, or nothing is written.
    const QString hash = QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
    const qint64 size = entry.value("size").toLongLong();
    if (hash != entry.value("sha256").toString() || (size >= 0 && size != data.size()))
        return fail("mismatch");
    const QString path = QDir(m_directory).filePath(id);
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit())
        return fail("write");
    // A plugin is a program: executable once it is whole.
    if (!QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner
                                         | QFileDevice::ReadGroup | QFileDevice::ExeGroup
                                         | QFileDevice::ReadOther | QFileDevice::ExeOther))
        return fail("write");
    scanFolder();
    emit changed();
}

void Store::remove(const QString &id) {
    if (!validId(id) || !m_installed.contains(id))
        return;
    m_problem.clear();
    const QString path = QDir(m_directory).filePath(id);
    // To the trash, so a removal can be undone; the folder's watcher stops it.
    const bool gone = m_useTrash ? QFile::moveToTrash(path) : QFile::remove(path);
    if (!gone)
        return fail("remove");
    scanFolder();
    emit changed();
}

void Store::fail(const QString &problem) {
    m_problem = problem;
    emit changed();
}
