#include "native_trash_mac.h"

#include <QFileInfo>
#include <QObject>
#include <QString>

#import <Foundation/Foundation.h>

namespace NativeTrashMac {

bool moveToTrash(const QString &path, QString *storedPath, QString *error)
{
    @autoreleasepool {
        NSString *source = path.toNSString();
        if (source == nil) {
            if (error)
                *error = QObject::tr("Could not read the path of %1.").arg(QFileInfo(path).fileName());
            return false;
        }

        NSURL *url = [NSURL fileURLWithPath:source];
        NSURL *resulting = nil;
        NSError *nsError = nil;
        const BOOL moved = [[NSFileManager defaultManager] trashItemAtURL:url
                                                       resultingItemURL:&resulting
                                                                  error:&nsError];
        if (!moved) {
            if (error) {
                const QString reason
                    = nsError ? QString::fromNSString(nsError.localizedDescription) : QString();
                *error = reason.isEmpty()
                    ? QObject::tr("Could not move %1 to the Trash.").arg(QFileInfo(path).fileName())
                    : reason;
            }
            return false;
        }
        if (resulting == nil || resulting.path == nil) {
            if (error) {
                *error = QObject::tr("The Trash did not report where %1 went.")
                             .arg(QFileInfo(path).fileName());
            }
            return false;
        }
        if (storedPath)
            *storedPath = QString::fromNSString(resulting.path);
        return true;
    }
}

} // namespace NativeTrashMac
