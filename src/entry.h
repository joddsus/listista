#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QMetaType>
#include <QString>

// One row in a lister. Deliberately a plain value type: the worker thread
// produces these, the model owns them, the delegate only reads them.
struct Entry
{
    QString name;
    // The exact bytes of a local name that has no lossless QString form. Empty
    // for every ordinary name and for every backend that has no byte names.
    // `name` carries the escaped display form in that case; only a rename or a
    // delete can act on the entry, and only through these bytes.
    QByteArray rawName;
    qint64 size = 0;
    // True when the backend knows the exact byte size, so a zero size can be
    // told apart from "this server did not report one" before a move deletes
    // the source.
    bool hasSize = false;
    // Recursive byte total for a folder, filled in after a background scan.
    // It is kept apart from `size` because that field is the backend's own
    // size and is used to check a move before the source is deleted.
    qint64 folderSize = 0;
    bool hasFolderSize = false;
    // SHA-256 of the member, when the backend can list it cheaply. Empty means
    // the copy has to be read back to be verified.
    QString digest;
    QDateTime modified;
    bool isDir = false;
    // A link is its own row kind for the status summary even when it points at
    // a folder. isDir still describes how the row behaves when opened.
    bool isSymLink = false;
    // The backend could not obtain the entry's metadata. The row stays in the
    // listing; only the summary needs to distinguish it.
    bool unreadable = false;
};

Q_DECLARE_METATYPE(Entry)
