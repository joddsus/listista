#pragma once

#include <QString>
#include <QStringList>

#include "entry.h"

// Listi's "Select files of same type": visible ordinary files sharing the
// clicked file's case-insensitive extension. It is extension matching, not
// MIME detection, and a recognised compressed-TAR suffix is one type rather
// than a plain compressed stream. Folders, links and unreadable rows never
// join, because they are not ordinary files.
namespace TypeSelection {

inline QString suffixOf(const QString &name)
{
    // Longest first: "backup.tar.gz" is a .tar.gz, while "image.gz" is a plain
    // compressed stream and "notes.tar" is a tar archive without a wrapper.
    static const QStringList compound = {
        QStringLiteral(".tar.bz2"), QStringLiteral(".tar.lzma"), QStringLiteral(".tar.gz"),
        QStringLiteral(".tar.xz"),  QStringLiteral(".tar.zst"),  QStringLiteral(".tar.lz"),
        QStringLiteral(".tar.z"),
    };

    const QString lower = name.toLower();
    for (const QString &suffix : compound) {
        if (lower.endsWith(suffix))
            return suffix;
    }

    const int dot = lower.lastIndexOf(QLatin1Char('.'));
    // A leading dot names a hidden file, not an extension; a trailing dot does
    // not name one either.
    if (dot <= 0 || dot == lower.size() - 1)
        return QString();
    return lower.mid(dot);
}

inline bool isOrdinaryFile(const Entry &entry)
{
    return !entry.isDir && !entry.isSymLink && !entry.unreadable;
}

inline bool matches(const Entry &entry, const QString &suffix)
{
    return isOrdinaryFile(entry) && suffixOf(entry.name) == suffix;
}

} // namespace TypeSelection
