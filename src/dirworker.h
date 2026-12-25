#pragma once

#include <QAtomicInt>
#include <QObject>
#include <QString>
#include <QVector>

#include "entry.h"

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

public slots:
    void scan(const QString &uri, quint64 token, bool showHidden, bool flat);

signals:
    // The names of a large local folder, sent before the full listing: a stat of
    // every entry is what makes a big folder slow, and the names are ready long
    // before it. The model replaces these rows when `scanned` arrives, so the
    // final order, sizes and kinds are unchanged.
    void provisional(const QString &uri, quint64 token, const QVector<Entry> &entries);
    void scanned(const QString &uri, quint64 token, const QVector<Entry> &entries);
    void failed(const QString &uri, quint64 token, const QString &error);

private:
    QAtomicInteger<quint64> m_currentToken{0};
};
