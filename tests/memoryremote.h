#pragma once

#include <QDateTime>
#include <QFile>
#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

#include "vfs.h"

// A local SFTP/SMB test double: an in-memory server that holds folders and
// files, reports size and date, and can be told to fail a listing, refuse a
// delete, or run a hook before a delete so a test can add or change an entry
// after the user confirmed the list.
class MemoryRemoteBackend : public VfsBackend
{
public:
    explicit MemoryRemoteBackend(QString scheme)
        : m_scheme(std::move(scheme))
    {
    }

    QString scheme() const override { return m_scheme; }
    bool writable() const override { return true; }

    void addDir(const QString &uri) { dirs.insert(uri); }
    void addFile(const QString &uri, const QByteArray &data, qint64 modifiedSecs = 1000)
    {
        files.insert(uri, data);
        mtimes.insert(uri, modifiedSecs);
    }
    void changeFile(const QString &uri, const QByteArray &data, qint64 modifiedSecs = 2000)
    {
        files.insert(uri, data);
        mtimes.insert(uri, modifiedSecs);
    }
    bool containsFile(const QString &uri) const { return files.contains(uri); }
    bool containsDir(const QString &uri) const { return dirs.contains(uri); }
    QByteArray fileData(const QString &uri) const { return files.value(uri); }

    bool list(const VfsUri &uri, bool, QVector<Entry> *entries, QString *error) override
    {
        if (beforeList)
            beforeList();
        const QString key = uri.toString();
        if (failAllList || failListFor.contains(key)) {
            if (error)
                *error = QStringLiteral("This server did not answer the listing.");
            return false;
        }
        entries->clear();
        QHash<QString, bool> children; // name -> isDir
        const QString prefix = key + QLatin1Char('/');
        for (auto it = files.constBegin(); it != files.constEnd(); ++it) {
            if (!it.key().startsWith(prefix))
                continue;
            const QString rest = it.key().mid(prefix.size());
            if (rest.isEmpty())
                continue;
            const int slash = rest.indexOf(QLatin1Char('/'));
            const QString name = slash < 0 ? rest : rest.left(slash);
            if (!children.contains(name))
                children.insert(name, false);
        }
        for (const QString &dir : dirs) {
            if (!dir.startsWith(prefix))
                continue;
            const QString rest = dir.mid(prefix.size());
            if (rest.isEmpty())
                continue;
            const int slash = rest.indexOf(QLatin1Char('/'));
            const QString name = slash < 0 ? rest : rest.left(slash);
            children.insert(name, true);
        }

        for (auto it = children.constBegin(); it != children.constEnd(); ++it) {
            Entry entry;
            entry.name = it.key();
            entry.isDir = it.value();
            if (!entry.isDir) {
                const QString child = VfsUri::childUri(key, entry.name);
                if (!omitMetadata) {
                    entry.size = files.value(child).size();
                    entry.hasSize = true;
                    entry.modified = QDateTime::fromSecsSinceEpoch(mtimes.value(child, 1000));
                }
            }
            entries->append(entry);
        }
        return true;
    }

    bool fetch(const VfsUri &uri, const QString &targetFile, QString *error) override
    {
        const auto it = files.constFind(uri.toString());
        if (it == files.constEnd()) {
            if (error)
                *error = QStringLiteral("%1 is not on this server").arg(vfsLeafName(uri.toString()));
            return false;
        }
        QFile out(targetFile);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            if (error)
                *error = QStringLiteral("Could not write the test download.");
            return false;
        }
        return out.write(it.value()) == it.value().size();
    }

    bool remove(const VfsUri &uri, bool recursive, QString *error) override
    {
        const QString key = uri.toString();
        removeUris.append(key);
        if (beforeRemove)
            beforeRemove(key);
        if (refuseRemove || refuseRemoveFor.contains(key)) {
            if (error)
                *error = QStringLiteral("This server does not allow deletes.");
            return false;
        }
        if (files.remove(key) > 0)
            return true;

        if (!dirs.contains(key)) {
            if (error)
                *error = QStringLiteral("%1 is not on this server").arg(vfsLeafName(key));
            return false;
        }

        const QString prefix = key + QLatin1Char('/');
        QStringList nestedFiles;
        for (auto it = files.constBegin(); it != files.constEnd(); ++it) {
            if (it.key().startsWith(prefix))
                nestedFiles.append(it.key());
        }
        QStringList nestedDirs;
        for (const QString &dir : dirs) {
            if (dir.startsWith(prefix))
                nestedDirs.append(dir);
        }
        if (!recursive && (!nestedFiles.isEmpty() || !nestedDirs.isEmpty())) {
            if (error)
                *error = QStringLiteral("%1 is not empty").arg(vfsLeafName(key));
            return false;
        }
        for (const QString &file : nestedFiles)
            files.remove(file);
        for (const QString &dir : nestedDirs)
            dirs.remove(dir);
        dirs.remove(key);
        return true;
    }

    QHash<QString, QByteArray> files;
    QSet<QString> dirs;
    QStringList removeUris;
    QStringList failListFor;
    QSet<QString> refuseRemoveFor;
    bool failAllList = false;
    bool omitMetadata = false;
    bool refuseRemove = false;
    std::function<void(const QString &)> beforeRemove;
    // Called at the start of every listing, on whatever thread lists. A test
    // can block here to keep a search running while it drives the Cancel path.
    std::function<void()> beforeList;

private:
    QHash<QString, qint64> mtimes;
    QString m_scheme;
};
