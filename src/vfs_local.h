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
    // Names and kinds only. On Unix the kind comes from the directory entry
    // (d_type) and only a link or an unknown kind is stat'ed, so a large folder
    // pays no stat per ordinary entry. The entries leave hasSize false.
    bool listNames(const VfsUri &uri, bool includeHidden, QVector<Entry> *entries,
                   QString *error) override;
    // The same listing, but the names are handed to `named` before their
    // metadata is read, from the one directory read this backend makes. The
    // entries in that call carry names only; the returned listing is the same.
    // `cancelled` is polled while the metadata is read; a true answer stops
    // the listing early and reports failure, so a stale scan can get out of
    // the way of a newer folder. A caller that does not pass it lists whole.
    bool listWithProvisional(const VfsUri &uri, bool includeHidden, QVector<Entry> *entries,
                             QString *error,
                             const std::function<void(const QVector<Entry> &)> &named,
                             const std::function<bool()> &cancelled = std::function<bool()>());
    bool fetch(const VfsUri &uri, const QString &targetFile, QString *error) override;
    bool fetchWithReplace(const VfsUri &uri, const QString &targetFile, QString *error,
                          bool replaceExisting) override;
    bool writable() const override { return true; }
    bool mkdir(const VfsUri &parent, const QString &name, QString *error) override;
    bool remove(const VfsUri &uri, bool recursive, QString *error) override;
    bool rename(const VfsUri &uri, const QString &newName, QString *newUri, QString *error) override;
    bool put(const VfsUri &targetDir, const QString &name, const QString &localFile,
             QString *error) override;
    bool putWithReplace(const VfsUri &targetDir, const QString &name, const QString &localFile,
                        QString *error, bool replaceExisting) override;
};
