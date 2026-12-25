#include "treesnapshot.h"

#include "filehash.h"
#include "rawwalk.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QObject>

#include <algorithm>

#ifdef Q_OS_UNIX
#include <unistd.h>
#endif

namespace {

using TreeSnapshot::Item;
using TreeSnapshot::Kind;

QString kindName(Kind kind)
{
    switch (kind) {
    case Kind::File:
        return QStringLiteral("file");
    case Kind::Dir:
        return QStringLiteral("folder");
    case Kind::SymLink:
        return QStringLiteral("link");
    case Kind::Other:
        break;
    }
    return QStringLiteral("other");
}

// The digest of a file the raw walker found, read through the exact bytes of
// its path, so a name that is not valid UTF-8 is hashed as the real file.
QString digestOfEntry(const RawWalk::Item &entry, QString *error)
{
#if defined(Q_OS_UNIX)
    const QByteArray raw = RawName::fileDigest(entry.rawFullPath);
    if (raw.size() == 32)
        return QString::fromLatin1(raw.toHex());
#else
    const QString digest
        = FileHash::hexDigest(QFile::decodeName(entry.rawFullPath), FileHash::Algorithm::Sha256,
                              nullptr);
    if (!digest.isEmpty())
        return digest;
#endif
    *error = QObject::tr("Could not read the file %1").arg(entry.relativePath);
    return QString();
}

QHash<QString, Item> byRelative(const QVector<Item> &items)
{
    QHash<QString, Item> map;
    for (const Item &item : items)
        map.insert(item.relative, item);
    return map;
}

QString describeDiff(const Item &expected, const Item *actual)
{
    if (!actual) {
        return QObject::tr("%1 is missing").arg(
            expected.relative.isEmpty() ? QStringLiteral("the item") : expected.relative);
    }
    if (expected.kind != actual->kind) {
        return QObject::tr("%1 changed from a %2 to a %3")
            .arg(expected.relative, kindName(expected.kind), kindName(actual->kind));
    }
    if (expected.kind == Kind::SymLink && expected.linkTarget != actual->linkTarget) {
        return QObject::tr("%1 points at %2 instead of %3")
            .arg(expected.relative, actual->linkTarget, expected.linkTarget);
    }
    if (expected.kind == Kind::File
        && (expected.size != actual->size || expected.digest != actual->digest)) {
        return QObject::tr("%1 does not match the source copy").arg(expected.relative);
    }
    return QString();
}

} // namespace

namespace TreeSnapshot {

Tree capture(const QString &root)
{
    Tree tree;
    const QFileInfo info(root);

    if (info.isSymLink()) {
        Item item;
        item.kind = Kind::SymLink;
        item.linkTarget = TreeSnapshot::readLinkTarget(root);
        tree.items.append(item);
        tree.complete = true;
        return tree;
    }

    if (!info.isDir()) {
        if (info.isFile()) {
            Item item;
            item.kind = Kind::File;
            item.size = info.size();
            item.digest = FileHash::hexDigest(root, FileHash::Algorithm::Sha256, nullptr);
            if (item.digest.isEmpty()) {
                tree.complete = false;
                tree.error = QObject::tr("Could not read the file %1").arg(root);
                return tree;
            }
            tree.items.append(item);
            tree.complete = true;
            return tree;
        }
        // Sockets, pipes and devices have no contents to compare, but their
        // presence still has to be accounted for.
        Item item;
        item.kind = Kind::Other;
        tree.items.append(item);
        tree.complete = true;
        return tree;
    }

    // The root itself is a real folder.
    Item rootItem;
    rootItem.kind = Kind::Dir;
    tree.items.append(rootItem);

    // The same raw walker the listing uses, so a child whose name is not valid
    // UTF-8 is part of the snapshot instead of silently missing from it. A move
    // that left such a child behind would otherwise pass verification.
    RawWalk::Options options;
    options.includeHidden = true;
    options.wantMetadata = true;
    QStringList unreadable;
    QString error;
    bool failed = false;
    const bool walked = RawWalk::walk(
        root, options,
        [&](const RawWalk::Item &entry) {
            Item item;
            item.relative = entry.relativePath;
            if (entry.isSymLink) {
                item.kind = Kind::SymLink;
                item.linkTarget = entry.linkTarget;
            } else if (entry.isDir) {
                item.kind = Kind::Dir;
            } else if (entry.isFile) {
                item.kind = Kind::File;
                item.size = entry.size;
                item.digest = digestOfEntry(entry, &error);
                if (item.digest.isEmpty()) {
                    failed = true;
                    return false;
                }
            } else {
                item.kind = Kind::Other;
            }
            tree.items.append(item);
            return true;
        },
        &error, &unreadable);

    if (!walked) {
        tree.complete = false;
        tree.error = QStringLiteral("Could not read the folder %1").arg(root);
        return tree;
    }
    if (failed) {
        tree.complete = false;
        tree.error = error;
        return tree;
    }
    if (!unreadable.isEmpty()) {
        tree.complete = false;
        tree.error = QObject::tr("Could not read the folder %1").arg(unreadable.first());
        return tree;
    }

    tree.complete = true;
    std::sort(tree.items.begin(), tree.items.end(), [](const Item &a, const Item &b) {
        return a.relative < b.relative;
    });
    return tree;
}

QStringList compare(const Tree &expected, const Tree &actual)
{
    QStringList differences;
    if (!expected.complete) {
        differences.append(expected.error.isEmpty()
                               ? QObject::tr("The source tree could not be read")
                               : expected.error);
        return differences;
    }
    if (!actual.complete) {
        differences.append(actual.error.isEmpty()
                               ? QObject::tr("The destination tree could not be read")
                               : actual.error);
        return differences;
    }

    const QHash<QString, Item> actualItems = byRelative(actual.items);
    for (const Item &item : expected.items) {
        const auto found = actualItems.constFind(item.relative);
        const QString difference = describeDiff(item, found == actualItems.constEnd() ? nullptr : &*found);
        if (!difference.isEmpty())
            differences.append(difference);
    }

    const QHash<QString, Item> expectedItems = byRelative(expected.items);
    for (const Item &item : actual.items) {
        if (!expectedItems.contains(item.relative))
            differences.append(QObject::tr("%1 is not in the source").arg(item.relative));
    }

    return differences;
}

QStringList missing(const Tree &expected, const Tree &actual)
{
    QStringList differences;
    if (!expected.complete) {
        differences.append(expected.error.isEmpty()
                               ? QObject::tr("The source tree could not be read")
                               : expected.error);
        return differences;
    }
    if (!actual.complete) {
        differences.append(actual.error.isEmpty()
                               ? QObject::tr("The destination tree could not be read")
                               : actual.error);
        return differences;
    }

    const QHash<QString, Item> actualItems = byRelative(actual.items);
    for (const Item &item : expected.items) {
        const auto found = actualItems.constFind(item.relative);
        const QString difference = describeDiff(item, found == actualItems.constEnd() ? nullptr : &*found);
        if (!difference.isEmpty())
            differences.append(difference);
    }
    return differences;
}

QString readLinkTarget(const QString &path)
{
#ifdef Q_OS_UNIX
    QByteArray buffer;
    buffer.resize(4096);
    const ssize_t length = ::readlink(QFile::encodeName(path).constData(), buffer.data(),
                                      size_t(buffer.size()));
    if (length > 0)
        return QString::fromUtf8(buffer.constData(), int(length));
#endif
    return QFileInfo(path).symLinkTarget();
}

QString digestOf(const QString &path)
{
    return FileHash::hexDigest(path, FileHash::Algorithm::Sha256, nullptr);
}

QString fingerprint(const QString &path)
{
    const Tree tree = capture(path);
    if (!tree.complete)
        return QString();

    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (const Item &item : tree.items) {
        hash.addData(item.relative.toUtf8());
        hash.addData(QByteArray(1, '\0'));
        hash.addData(kindName(item.kind).toUtf8());
        hash.addData(QByteArray(1, '\0'));
        hash.addData(QByteArray::number(item.size));
        hash.addData(QByteArray(1, '\0'));
        hash.addData(item.linkTarget.toUtf8());
        hash.addData(QByteArray(1, '\0'));
        hash.addData(item.digest.toUtf8());
        hash.addData(QByteArray(1, '\n'));
    }
    return QString::fromLatin1(hash.result().toHex());
}

} // namespace TreeSnapshot
