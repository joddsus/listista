#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

#include "entry.h"
#include "format.h"

// What the selected rows add up to, in the terms Listi's selection summary
// uses: the selected file bytes, folder and link counts, and the rows whose
// backend did not report a size. Folder contents and link targets are never
// walked, so selecting a huge folder stays cheap.
struct SelectionSummary
{
    int total = 0;
    int folders = 0;
    int files = 0;
    int symlinks = 0;
    int unreadable = 0;
    qint64 bytes = 0;
    int unknownSizes = 0;

    bool isEmpty() const { return total == 0; }

    // Classifies the entries the way DirModel::visibleCounts() classifies a
    // listing: unreadable wins over the nominal kind, so the parts add up to
    // total. Only regular files contribute bytes; a folder has no size of its
    // own, and a link's target is not read.
    static SelectionSummary of(const QVector<Entry> &entries)
    {
        SelectionSummary summary;
        summary.total = entries.size();
        for (const Entry &entry : entries) {
            if (entry.unreadable)
                ++summary.unreadable;
            else if (entry.isSymLink)
                ++summary.symlinks;
            else if (entry.isDir)
                ++summary.folders;
            else
                ++summary.files;

            if (!entry.isDir && !entry.isSymLink && !entry.unreadable) {
                if (entry.hasSize)
                    summary.bytes += entry.size;
                else
                    ++summary.unknownSizes;
            }
        }
        return summary;
    }

    // The footer segment, e.g. "3 selected · 1 folder · 1 file · 10 B". An
    // empty selection has no segment at all; zero kinds and an empty byte total
    // are omitted instead of being printed as zeroes.
    QString describe() const
    {
        if (isEmpty())
            return QString();

        QStringList parts;
        parts << (total == 1 ? QObject::tr("1 selected")
                             : QObject::tr("%1 selected").arg(total));
        if (folders > 0)
            parts << folderCount(folders);
        if (files > 0)
            parts << fileCount(files);
        if (symlinks > 0)
            parts << symlinkCount(symlinks);
        if (unreadable > 0)
            parts << unreadableCount(unreadable);
        if (bytes > 0)
            parts << humanSize(bytes);
        if (unknownSizes > 0) {
            parts << (unknownSizes == 1
                          ? QObject::tr("1 size unknown")
                          : QObject::tr("%1 sizes unknown").arg(unknownSizes));
        }
        return parts.join(QStringLiteral("  ·  "));
    }
};
