#pragma once

#include <QString>
#include <QVector>

#include <functional>

#include "entry.h"

// Recursive local scan used by Flat View. Entry names are paths relative to the
// scanned root so the same listing can sort by subfolder and open real files.
namespace FlatScan {

// `cancelled` is polled per entry; when it answers true the scan stops and
// returns an empty list, because a partial tree must not look like a listing.
QVector<Entry> scanLocal(const QString &root, bool showHidden, QString *error = nullptr,
                         int maxEntries = 20000,
                         const std::function<bool()> &cancelled = std::function<bool()>());

} // namespace FlatScan
