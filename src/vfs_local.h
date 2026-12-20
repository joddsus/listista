#pragma once

#include <functional>

#include "vfs.h"

// Local directories. The fast path: no protocol overhead, and the only backend
// that can be written to.
class LocalBackend : public VfsBackend
{
public:
    QString scheme() const override { return QStringLiteral("file"); }
    bool list(const VfsUri &uri, bool includeHidden, QVector<Entry> *entries,
              QString *error) override;
    // The same listing, but the names are handed to `named` before their
    // metadata is read, from the one directory read this backend makes. The
    // entries in that call carry names only; the returned listing is the same.
    bool listWithProvisional(const VfsUri &uri, bool includeHidden, QVector<Entry> *entries,
                             QString *error,
                             const std::function<void(const QVector<Entry> &)> &named);
    bool fetch(const VfsUri &uri, const QString &targetFile, QString *error) override;
    bool writable() const override { return true; }
    bool mkdir(const VfsUri &parent, const QString &name, QString *error) override;
    bool remove(const VfsUri &uri, bool recursive, QString *error) override;
    bool rename(const VfsUri &uri, const QString &newName, QString *newUri, QString *error) override;
    bool put(const VfsUri &targetDir, const QString &name, const QString &localFile, QString *error) override;
};
