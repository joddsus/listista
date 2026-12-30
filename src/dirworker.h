#pragma once

#include <QAtomicInt>
#include <QMetaType>
#include <QObject>
#include <QString>
#include <QVector>

#include "entry.h"

// One folder's recursive size, sent to the model after the listing.
struct FolderSizeUpdate
{
    QString name;
    qint64 bytes = 0;
    // False when the folder could not be read; the row shows no size then.
    bool hasSize = false;
};

Q_DECLARE_METATYPE(FolderSizeUpdate)

// Scans a location off the UI thread. One scan at a time; a stale result is
// discarded by the token, so a slow archive or a slow FTP site never blocks the
// window or overwrites a newer listing.
class DirWorker : public QObject
{
    Q_OBJECT

public:
    // Called on the UI thread before a newer scan is queued. The scan that is
    // running stops at its next check when its token is no longer current, so
    // a folder that was left behind does not hold up the folder now shown.
    // Safe to call from another thread: it touches only one atomic value.
    void setCurrentToken(quint64 token);

    // Work limits for the automatic folder-size pass of one listing, so a very
    // large tree stays fast. Folders past the folder limit and entries past the
    // entry budget keep no size; the listing itself is never affected.
    static constexpr int kDefaultMaxFolders = 1000;
    static constexpr int kDefaultMaxEntries = 200000;
    void setFolderSizeLimits(int maxFolders, int maxEntries);

public slots:
    void scan(const QString &uri, quint64 token, bool showHidden, bool flat,
              bool measureSizes);

signals:
    // The names of a large local folder, sent before the full listing: a stat of
    // every entry is what makes a big folder slow, and the names are ready long
    // before it. The model replaces these rows when `scanned` arrives, so the
    // final order, sizes and kinds are unchanged.
    void provisional(const QString &uri, quint64 token, const QVector<Entry> &entries);
    void scanned(const QString &uri, quint64 token, const QVector<Entry> &entries);
    void failed(const QString &uri, quint64 token, const QString &error);
    // Recursive sizes of the folder rows, sent in batches after `scanned`.
    // `done` is true on the last batch. A stale token discards the update.
    void folderSizes(const QString &uri, quint64 token,
                     const QVector<FolderSizeUpdate> &sizes, bool done);

private:
    // Measures each real folder row with the disk usage scanner. Runs on this
    // worker thread after the listing is sent, and stops when the token changes
    // or a work limit is reached.
    void measureFolderSizes(const QString &uri, quint64 token, const QVector<Entry> &entries);

    QAtomicInteger<quint64> m_currentToken{0};
    int m_maxFolders = kDefaultMaxFolders;
    int m_maxEntries = kDefaultMaxEntries;
};
