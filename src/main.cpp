#include "command.h"
#include "mainwindow.h"
#include "panel.h"
#include "settingsmigration.h"
#include "settingsafety.h"
#include "vfs.h"
#include "vfs_archive.h"
#include "vfs_curl.h"
#include "vfs_local.h"
#include "vfs_smb.h"

#include <memory>

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QIcon>
#include <QStandardPaths>
#include <QMap>
#include <QSettings>
#include <QTimer>
#include <QVariant>

#ifndef LISTISTA_VERSION
#define LISTISTA_VERSION "0.1.1"
#endif

namespace {

// The previous build stored its settings as Lister. Copy them once to the new
// Listista location; the old file is left untouched so a rollback still works.
void migrateLegacySettings()
{
    QSettings legacy(QStringLiteral("Lister"), QStringLiteral("Lister"));
    QSettings current(QStringLiteral("Listista"), QStringLiteral("Listista"));

    const QFileInfo currentFile(current.fileName());
    SettingsMigration::State state;
    state.legacyHasKeys = !legacy.allKeys().isEmpty();
    state.currentFileExists = currentFile.exists();
    // A file that exists but cannot be opened for reading is treated as
    // unreadable and is preserved instead of being overwritten.
    state.currentFileReadable = !state.currentFileExists
        || QFile(currentFile.absoluteFilePath()).open(QIODevice::ReadOnly);
    state.currentHasKeys = !current.allKeys().isEmpty();

    if (!SettingsMigration::shouldCopyLegacy(state))
        return;

    // Copy through the validated, atomic writer instead of mutating the new
    // settings file in place. An unreadable destination is never overwritten.
    QMap<QString, QVariant> values;
    for (const QString &key : legacy.allKeys()) {
        if (!SettingsSafety::isValidKey(key))
            continue;
        const QVariant value = legacy.value(key);
        if (!SettingsSafety::isValidValue(value))
            continue;
        values.insert(key, SettingsSafety::sanitizeValue(value));
    }
    if (values.isEmpty())
        return;
    if (!SettingsSafety::canReadFile(current.fileName()))
        return;
    SettingsSafety::updateSettings(current.fileName(), values);
}

} // namespace

int main(int argc, char *argv[])
{
    QApplication app(argc, argv);

    // Very large pictures must decode for the preview and the thumbnails, not
    // only show their name and kind.
    allowLargePreviewImages();

    QApplication::setOrganizationName(QStringLiteral("Listista"));
    QApplication::setApplicationName(QStringLiteral("Listista"));
    QApplication::setApplicationDisplayName(QStringLiteral("Listista"));
    QApplication::setApplicationVersion(QString::fromLatin1(LISTISTA_VERSION));
    QApplication::setDesktopFileName(QStringLiteral("listista"));

    // Use the packaged icon for the window. The same icon is embedded in
    // the binary, so a bare system with no icon theme (or a package installed
    // outside the XDG data dirs) still gets a window icon; a theme icon is a
    // fallback for a build that has no resources.
    QIcon appIcon(QStringLiteral(":/icons/listista-256.png"));
    if (appIcon.isNull() || appIcon.pixmap(32, 32).isNull())
        appIcon = QIcon::fromTheme(QStringLiteral("listista"));
    if (appIcon.isNull() || appIcon.pixmap(32, 32).isNull())
        appIcon = QIcon::fromTheme(QStringLiteral("system-file-manager"));
    if (!appIcon.isNull() && !appIcon.pixmap(32, 32).isNull())
        QApplication::setWindowIcon(appIcon);

    migrateLegacySettings();

    // Every browsable namespace is registered here, in one place.
    Vfs::instance().addBackend(std::make_shared<LocalBackend>());
    Vfs::instance().addBackend(std::make_shared<ArchiveBackend>());
    Vfs::instance().addBackend(std::make_shared<CurlBackend>(QStringLiteral("ftp")));
    Vfs::instance().addBackend(std::make_shared<CurlBackend>(QStringLiteral("ftps")));
    Vfs::instance().addBackend(std::make_shared<CurlBackend>(QStringLiteral("ftpes")));
    Vfs::instance().addBackend(std::make_shared<CurlBackend>(QStringLiteral("sftp")));
    Vfs::instance().addBackend(std::make_shared<CurlBackend>(QStringLiteral("webdav")));
    Vfs::instance().addBackend(std::make_shared<CurlBackend>(QStringLiteral("webdavs")));
    Vfs::instance().addBackend(std::make_shared<SmbBackend>());

    QString startPath;
    QString screenshotPath;

    const QStringList args = QApplication::arguments();
    for (int i = 1; i < args.size(); ++i) {
        if ((args.at(i) == QLatin1String("--path") || args.at(i) == QLatin1String("-p"))
            && i + 1 < args.size()) {
            startPath = args.at(++i);
        } else if (args.at(i) == QLatin1String("--screenshot") && i + 1 < args.size()) {
            screenshotPath = args.at(++i);
        }
    }

    MainWindow window(startPath);
    window.show();
    window.sourcePanel()->focusLister();

    // Headless verification hook: render one frame to PNG and exit, so the UI
    // can be inspected without a compositor.
    if (!screenshotPath.isEmpty()) {
        // The variable has to be read before `ok` decides anything: the old
        // form tested `ok` first, which is false on entry, so the delay was
        // always 200 ms and a slow folder was captured before it had loaded.
        bool ok = false;
        const int requested = qEnvironmentVariableIntValue("LISTER_SCREENSHOT_DELAY", &ok);
        const int delay = ok ? qMax(100, requested) : 200;
        // Verification hook: a command id can be run before the capture, so a
        // menu command is demonstrable against the real binary without a
        // compositor or a pointer. Only active together with --screenshot.
        const QString command = qEnvironmentVariable("LISTER_SCREENSHOT_COMMAND");
        if (!command.isEmpty()) {
            QTimer::singleShot(delay / 2, &window, [&window, command]() {
                CommandContext context;
                context.sourcePath = window.sourcePanel()->uri();
                context.destPath = window.destPanel()->uri();
                context.selection = window.sourcePanel()->selection();
                if (!CommandRegistry::instance().run(command, context))
                    qWarning("could not run screenshot command %s", qPrintable(command));
            });
        }
        QTimer::singleShot(delay, &window, [&window, screenshotPath]() {
            const QPixmap pixmap = window.grab();
            if (!pixmap.save(screenshotPath))
                qWarning("could not save screenshot to %s", qPrintable(screenshotPath));
            QApplication::quit();
        });
    }

    return app.exec();
}
