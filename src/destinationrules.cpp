#include "destinationrules.h"

#include <QFileInfo>

namespace Destination {

namespace {

struct Rules {
    qint64 maxFileSize = 0;
    int maxNameLength = 0;
    int maxPathLength = 0;
    bool lengthInBytes = false;
    QString forbiddenChars;
    bool reservedNames = false;
    bool trailingDotOrSpace = false;
    bool caseInsensitive = false;
    int timestampGranularityMs = 1;
    bool storesPosixPermissions = true;
};

Rules rulesFor(Filesystem filesystem)
{
    Rules rules;
    switch (filesystem) {
    case Filesystem::Fat32:
        rules.maxFileSize = Q_INT64_C(0xFFFFFFFF);
        rules.maxNameLength = 255;
        rules.maxPathLength = 260;
        rules.forbiddenChars = QStringLiteral("<>:\"/\\|?*");
        rules.reservedNames = true;
        rules.trailingDotOrSpace = true;
        rules.caseInsensitive = true;
        rules.timestampGranularityMs = 2000;
        rules.storesPosixPermissions = false;
        break;
    case Filesystem::ExFat:
        rules.maxFileSize = Q_INT64_C(0xFFFFFFFFFFFFFFFF);
        rules.maxNameLength = 255;
        rules.maxPathLength = 32767;
        rules.forbiddenChars = QStringLiteral("<>:\"/\\|?*");
        rules.reservedNames = true;
        rules.trailingDotOrSpace = true;
        rules.caseInsensitive = true;
        rules.timestampGranularityMs = 10;
        rules.storesPosixPermissions = false;
        break;
    case Filesystem::Ntfs:
        rules.maxFileSize = Q_INT64_C(1) << 44; // 16 TiB
        rules.maxNameLength = 255;
        rules.maxPathLength = 32767;
        rules.forbiddenChars = QStringLiteral("<>:\"/\\|?*");
        rules.reservedNames = true;
        rules.trailingDotOrSpace = true;
        rules.caseInsensitive = true;
        rules.timestampGranularityMs = 1;
        rules.storesPosixPermissions = false;
        break;
    case Filesystem::Ext4:
        rules.maxFileSize = Q_INT64_C(1) << 44; // 16 TiB
        rules.maxNameLength = 255;
        rules.maxPathLength = 4096;
        rules.lengthInBytes = true;
        rules.forbiddenChars = QStringLiteral("/");
        rules.caseInsensitive = false;
        rules.timestampGranularityMs = 1;
        break;
    case Filesystem::HfsPlus:
        rules.maxFileSize = Q_INT64_C(1) << 63; // 8 EiB
        rules.maxNameLength = 255;
        rules.maxPathLength = 1024;
        rules.forbiddenChars = QStringLiteral(":/");
        rules.caseInsensitive = true;
        rules.timestampGranularityMs = 1000;
        break;
    case Filesystem::Apfs:
        rules.maxFileSize = Q_INT64_C(1) << 63; // 8 EiB
        rules.maxNameLength = 255;
        rules.maxPathLength = 1024;
        rules.lengthInBytes = true;
        rules.forbiddenChars = QStringLiteral("/");
        rules.caseInsensitive = true;
        rules.timestampGranularityMs = 1;
        break;
    case Filesystem::None:
        break;
    }
    return rules;
}

bool isReservedName(const QString &name)
{
    static const QStringList reserved{
        QStringLiteral("CON"),  QStringLiteral("PRN"),  QStringLiteral("AUX"),
        QStringLiteral("NUL"),  QStringLiteral("CLOCK$"),
        QStringLiteral("COM1"), QStringLiteral("COM2"), QStringLiteral("COM3"),
        QStringLiteral("COM4"), QStringLiteral("COM5"), QStringLiteral("COM6"),
        QStringLiteral("COM7"), QStringLiteral("COM8"), QStringLiteral("COM9"),
        QStringLiteral("LPT1"), QStringLiteral("LPT2"), QStringLiteral("LPT3"),
        QStringLiteral("LPT4"), QStringLiteral("LPT5"), QStringLiteral("LPT6"),
        QStringLiteral("LPT7"), QStringLiteral("LPT8"), QStringLiteral("LPT9"),
    };
    const QString base = name.section(QLatin1Char('.'), 0, 0).trimmed().toUpper();
    return reserved.contains(base);
}

int utf8Length(const QString &text)
{
    return text.toUtf8().size();
}

} // namespace

QString label(Filesystem filesystem)
{
    switch (filesystem) {
    case Filesystem::Fat32:
        return QStringLiteral("FAT32");
    case Filesystem::ExFat:
        return QStringLiteral("exFAT");
    case Filesystem::Ntfs:
        return QStringLiteral("NTFS");
    case Filesystem::Ext4:
        return QStringLiteral("ext4");
    case Filesystem::HfsPlus:
        return QStringLiteral("HFS+");
    case Filesystem::Apfs:
        return QStringLiteral("APFS");
    case Filesystem::None:
        break;
    }
    return QStringLiteral("None");
}

qint64 maxFileSize(Filesystem filesystem)
{
    return rulesFor(filesystem).maxFileSize;
}

bool caseInsensitive(Filesystem filesystem)
{
    return rulesFor(filesystem).caseInsensitive;
}

qint64 timestampGranularityMs(Filesystem filesystem)
{
    return rulesFor(filesystem).timestampGranularityMs;
}

QVector<Problem> check(const Context &context, const QString &name)
{
    QVector<Problem> problems;
    if (context.filesystem == Filesystem::None || name.isEmpty())
        return problems;

    const Rules rules = rulesFor(context.filesystem);
    const QString filesystem = label(context.filesystem);

    // A slash separates path components on every supported filesystem, so it
    // can never be part of a file name. A backslash is a separator only on
    // Windows filesystems; on ext4, APFS and HFS+ it is an ordinary character,
    // and the per-filesystem forbidden list below decides about it.
    if (name == QStringLiteral(".") || name == QStringLiteral("..")
        || name.contains(QLatin1Char('/'))) {
        problems.append({Severity::Error,
                         QObject::tr("\"%1\" is not a single file name").arg(name)});
        return problems;
    }

    if (context.fileSize > 0 && rules.maxFileSize > 0
        && context.fileSize > rules.maxFileSize) {
        problems.append(
            {Severity::Error,
             QObject::tr("%1 is larger than %2 allows for one file (%3 bytes)")
                 .arg(name, filesystem)
                 .arg(rules.maxFileSize)});
    }

    const int nameLength = rules.lengthInBytes ? utf8Length(name) : name.size();
    if (nameLength > rules.maxNameLength) {
        problems.append(
            {Severity::Error,
             QObject::tr("The name %1 is %2 long; %3 allows at most %4")
                 .arg(name)
                 .arg(rules.lengthInBytes ? QObject::tr("%1 bytes").arg(nameLength)
                                          : QObject::tr("%1 characters").arg(nameLength))
                 .arg(filesystem)
                 .arg(rules.maxNameLength)});
    }

    const QString fullPath = context.destinationPath.isEmpty()
        ? name
        : context.destinationPath + QLatin1Char('/') + name;
    const int pathLength = rules.lengthInBytes ? utf8Length(fullPath) : fullPath.size();
    if (rules.maxPathLength > 0 && pathLength > rules.maxPathLength) {
        problems.append(
            {Severity::Error,
             QObject::tr("The full path is %1 long; %2 allows at most %3")
                 .arg(pathLength)
                 .arg(filesystem)
                 .arg(rules.maxPathLength)});
    }

    for (const QChar character : name) {
        if (character.unicode() < 0x20) {
            problems.append({Severity::Error,
                             QObject::tr("%1 contains a control character").arg(name)});
            break;
        }
    }
    for (const QChar character : rules.forbiddenChars) {
        if (name.contains(character)) {
            problems.append({Severity::Error,
                             QObject::tr("%1 contains \"%2\", which %3 does not allow")
                                 .arg(name, QString(character), filesystem)});
            break;
        }
    }

    if (rules.reservedNames && isReservedName(name)) {
        problems.append({Severity::Error,
                         QObject::tr("%1 is a reserved device name on %2")
                             .arg(name, filesystem)});
    }

    if (rules.trailingDotOrSpace
        && (name.endsWith(QLatin1Char('.')) || name.endsWith(QLatin1Char(' ')))) {
        problems.append(
            {Severity::Error,
             QObject::tr("%1 ends with a dot or space, which %2 does not keep")
                 .arg(name, filesystem)});
    }

    if (rules.caseInsensitive) {
        const QString twin = context.siblings.caseTwin(name);
        if (!twin.isEmpty()) {
            problems.append(
                {Severity::Error,
                 QObject::tr("%1 and %2 differ only by case, and %3 treats them as one name")
                     .arg(name, twin, filesystem)});
        }
    }

    if (!rules.storesPosixPermissions && context.hasPermissions) {
        problems.append(
            {Severity::Warning,
             QObject::tr("Owner and permission bits are not stored on %1").arg(filesystem)});
    }

    if (context.hasTimestamp && rules.timestampGranularityMs > 1) {
        problems.append(
            {Severity::Warning,
             QObject::tr("The modification time is rounded to %1 on %2")
                 .arg(rules.timestampGranularityMs >= 1000
                          ? QObject::tr("%1 seconds")
                                .arg(double(rules.timestampGranularityMs) / 1000.0)
                          : QObject::tr("%1 milliseconds").arg(rules.timestampGranularityMs),
                      filesystem)});
    }

    return problems;
}

bool hasError(const QVector<Problem> &problems)
{
    for (const Problem &problem : problems) {
        if (problem.severity == Severity::Error)
            return true;
    }
    return false;
}

bool hasWarning(const QVector<Problem> &problems)
{
    for (const Problem &problem : problems) {
        if (problem.severity == Severity::Warning)
            return true;
    }
    return false;
}

} // namespace Destination
