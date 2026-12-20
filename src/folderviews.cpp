#include "folderviews.h"

#include <QDir>
#include <QSettings>
#include <QStringList>
#include <QUrl>

namespace {

const QString kPrefix = QStringLiteral("view/mode/");
const QString kDefaultKey = QStringLiteral("view/mode/default");

// Older versions stored only the icon/details choice: one global boolean under
// ui/iconView and one per folder under view/iconView/<uri>. That boolean meant
// the 96 px thumbnail grid this build calls Thumbnails, so a configuration
// written before the other sizes existed keeps its look. Every new write uses
// view/mode, and remembering or forgetting a folder clears the old record so it
// cannot come back through the fallback.
const QString kLegacyDefaultKey = QStringLiteral("ui/iconView");
const QString kLegacyPrefix = QStringLiteral("view/iconView/");

// One location, one record. A typed address can be a plain path while a panel's
// own URI is a file:// URL, and "/tmp/" names the same folder as "/tmp", so the
// lookup key is computed rather than taken from the text as typed. URIs are
// never trimmed: a trailing space is part of a file name.
QString canonical(const QString &uri)
{
    QString text = uri;
    if (text.startsWith(QLatin1Char('/')))
        text = QStringLiteral("file://") + QDir::cleanPath(text);
    // "file:///" is the root and keeps its slash; nothing else needs one.
    while (text.size() > 8 && text.endsWith(QLatin1Char('/')))
        text.chop(1);
    return text;
}

QString encode(const QString &text)
{
    return QString::fromLatin1(QUrl::toPercentEncoding(text));
}

bool parse(const QString &text, FolderViews::Mode *mode)
{
    // Hand-edited settings should not be rejected over a space or a hyphen, so
    // "large icons", "large-icons" and "largeIcons" all name one mode.
    QString clean = text.trimmed().toLower();
    clean.remove(QLatin1Char(' '));
    clean.remove(QLatin1Char('-'));
    clean.remove(QLatin1Char('_'));
    if (clean == QLatin1String("details")) {
        if (mode)
            *mode = FolderViews::Mode::Details;
        return true;
    }
    if (clean == QLatin1String("icons")) {
        if (mode)
            *mode = FolderViews::Mode::Icons;
        return true;
    }
    if (clean == QLatin1String("largeicons")) {
        if (mode)
            *mode = FolderViews::Mode::LargeIcons;
        return true;
    }
    if (clean == QLatin1String("thumbnails")) {
        if (mode)
            *mode = FolderViews::Mode::Thumbnails;
        return true;
    }
    if (clean == QLatin1String("miller")) {
        if (mode)
            *mode = FolderViews::Mode::Miller;
        return true;
    }
    return false;
}

QStringList legacyKeys(const QString &uri)
{
    QStringList keys;
    const QString canon = canonical(uri);
    // The old flag was written with whatever URI the panel had, which may have
    // been the typed text rather than the canonical form.
    keys.append(kLegacyPrefix + canon);
    if (uri != canon)
        keys.append(kLegacyPrefix + uri);
    return keys;
}

} // namespace

namespace FolderViews {

QString name(Mode mode)
{
    switch (mode) {
    case Mode::Icons:
        return QStringLiteral("icons");
    case Mode::LargeIcons:
        return QStringLiteral("large-icons");
    case Mode::Thumbnails:
        return QStringLiteral("thumbnails");
    case Mode::Miller:
        return QStringLiteral("miller");
    case Mode::Details:
        break;
    }
    return QStringLiteral("details");
}

bool fromName(const QString &text, Mode *mode)
{
    return parse(text, mode);
}

Mode defaultMode()
{
    QSettings settings;
    Mode mode = Mode::Details;
    if (parse(settings.value(kDefaultKey).toString(), &mode))
        return mode;
    if (settings.contains(kLegacyDefaultKey))
        return settings.value(kLegacyDefaultKey).toBool() ? Mode::Thumbnails : Mode::Details;
    return Mode::Details;
}

void setDefaultMode(Mode mode)
{
    QSettings settings;
    settings.setValue(kDefaultKey, name(mode));
}

bool storedMode(const QString &uri, Mode *mode)
{
    if (uri.isEmpty())
        return false;

    QSettings settings;
    Mode stored = Mode::Details;
    // A view/mode record wins even when it says Details: the folder was
    // deliberately left flat while the old boolean would have said icons.
    if (parse(settings.value(settingsKey(uri)).toString(), &stored)) {
        if (mode)
            *mode = stored;
        return true;
    }

    for (const QString &key : legacyKeys(uri)) {
        if (!settings.contains(key))
            continue;
        if (mode)
            *mode = settings.value(key).toBool() ? Mode::Thumbnails : Mode::Details;
        return true;
    }
    return false;
}

void remember(const QString &uri, Mode mode)
{
    if (uri.isEmpty())
        return;
    QSettings settings;
    settings.setValue(settingsKey(uri), name(mode));
    // Otherwise the old boolean would resurface once this record is forgotten.
    for (const QString &key : legacyKeys(uri))
        settings.remove(key);
}

bool forget(const QString &uri)
{
    if (uri.isEmpty())
        return false;

    QSettings settings;
    bool removed = false;
    const QString key = settingsKey(uri);
    if (settings.contains(key)) {
        settings.remove(key);
        removed = true;
    }
    for (const QString &legacy : legacyKeys(uri)) {
        if (!settings.contains(legacy))
            continue;
        settings.remove(legacy);
        removed = true;
    }
    return removed;
}

Mode modeFor(const QString &uri)
{
    Mode mode = Mode::Details;
    if (storedMode(uri, &mode))
        return mode;
    return defaultMode();
}

QString settingsKey(const QString &uri)
{
    return kPrefix + encode(canonical(uri));
}

} // namespace FolderViews
