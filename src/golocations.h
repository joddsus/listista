#pragma once

#include <QDir>
#include <QFileInfo>
#include <QObject>
#include <QStandardPaths>
#include <QString>

// Listi's Go menu has Parent, Root, Home, Desktop, Disks and Trash. Parent and
// Home already exist in Listista; these are the remaining portable locations.
// Each target is resolved on demand and reports honestly when the platform has
// none, so a command never invents a folder or creates one as a side effect.
namespace GoLocations {

struct Target
{
    QString path;
    QString reason; // set when path is empty

    bool isAvailable() const { return !path.isEmpty(); }
};

inline Target root()
{
    Target target;
    target.path = QDir::rootPath();
    if (target.path.isEmpty())
        target.reason = QObject::tr("No filesystem root is available.");
    return target;
}

// The user's desktop folder as XDG configures it. A desktop that was removed or
// never configured is a refusal, not a folder to create.
inline Target desktop()
{
    Target target;
    const QString configured =
        QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
    if (configured.isEmpty()) {
        target.reason = QObject::tr("No desktop folder is configured.");
        return target;
    }
    if (!QFileInfo(configured).isDir()) {
        target.reason = QObject::tr("The desktop folder does not exist.");
        return target;
    }
    target.path = configured;
    return target;
}

// The home trash Listista already manages. A machine that has never trashed a
// file has no folder yet; opening it must not create one.
inline Target trash()
{
    Target target;
    const QString base =
        QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    const QString path = base + QStringLiteral("/Trash/files");
    if (base.isEmpty() || !QFileInfo(path).isDir()) {
        target.reason = QObject::tr("The trash is not available yet.");
        return target;
    }
    target.path = path;
    return target;
}

} // namespace GoLocations
