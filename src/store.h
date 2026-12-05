#pragma once

#include <QFileSystemWatcher>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QUrl>
#include <QVariantList>

class QNetworkReply;

// The plugin store: the plugins in the folder, to remove, and the ones in the
// catalog that aren't there yet, to install.
//
// The catalog is store/index.json. The copy built into the island lists the
// bundled examples, which install from the binary itself, offline. The copy
// in the repository is read when the store opens and can add plugins the
// island was built without; those are downloaded, and only written once their
// size and sha256 match the catalog's.
class Store : public QObject {
    Q_OBJECT
    // Each: id, icon, name and description (maps of language to text), and
    // for the available ones whether they come from the binary.
    Q_PROPERTY(QVariantList installed READ installed NOTIFY changed)
    Q_PROPERTY(QVariantList available READ available NOTIFY changed)
    // Reading the repository's catalog.
    Q_PROPERTY(bool loading READ loading NOTIFY changed)
    // The plugin being installed, or "".
    Q_PROPERTY(QString busy READ busy NOTIFY changed)
    // What went wrong last: "", "offline", "download", "mismatch", "write" or "remove".
    Q_PROPERTY(QString problem READ problem NOTIFY changed)

public:
    // The repository's catalog and plugins are read from under `remote`.
    // Removing moves a plugin to the trash unless `useTrash` is false.
    explicit Store(const QString &pluginDirectory, const QUrl &remote = defaultRemote(), bool useTrash = true,
                   QObject *parent = nullptr);

    static QUrl defaultRemote();

    QVariantList installed() const;
    QVariantList available() const;
    bool loading() const { return m_indexReply != nullptr; }
    QString busy() const { return m_busy; }
    QString problem() const { return m_problem; }

    // Reads the folder again, and the repository's catalog.
    Q_INVOKABLE void refresh();
    Q_INVOKABLE void install(const QString &id);
    Q_INVOKABLE void remove(const QString &id);

signals:
    void changed();

private:
    void readCatalog(const QByteArray &json, bool bundled);
    void scanFolder();
    void finishInstall(const QString &id, const QByteArray &data);
    void fail(const QString &problem);
    QVariantMap describe(const QString &id) const;

    QString m_directory;
    QUrl m_remote;
    bool m_useTrash;
    QNetworkAccessManager m_network;
    QFileSystemWatcher m_watcher;
    QList<QVariantMap> m_catalog; // in the catalog's order
    QStringList m_installed;
    QPointer<QNetworkReply> m_indexReply;
    QString m_busy;
    QString m_problem;
};
