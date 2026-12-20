#include "sortstate.h"

#include <QCoreApplication>
#include <QSettings>
#include <QStringList>

namespace {

QString translated(const char *text)
{
    return QCoreApplication::translate("SortState", text);
}

// Hand-edited configuration should not have to spell these exactly: "Large
// icons" and "large_icons" both work for FolderViews, and the same tolerance is
// cheap here.
QString normalized(const QString &text)
{
    QString result;
    result.reserve(text.size());
    for (const QChar c : text) {
        if (c == QLatin1Char(' ') || c == QLatin1Char('-') || c == QLatin1Char('_'))
            continue;
        result.append(c.toLower());
    }
    return result;
}

// Compare two runs of digits as numbers. The runs can be longer than any
// integer a file could be numbered with, so the length after the leading zeros
// is compared first and the digits are compared one at a time; nothing is ever
// converted to an int that a long name could overflow.
int compareDigitRuns(const QString &a, int aBegin, int aEnd, const QString &b, int bBegin,
                     int bEnd)
{
    // isDigit() accepts every Unicode decimal digit, so compare digit values
    // rather than UTF-16 code points: "2" must come before "9" in any script.
    while (aBegin < aEnd && a.at(aBegin).digitValue() == 0)
        ++aBegin;
    while (bBegin < bEnd && b.at(bBegin).digitValue() == 0)
        ++bBegin;

    const int aLength = aEnd - aBegin;
    const int bLength = bEnd - bBegin;
    if (aLength != bLength)
        return aLength < bLength ? -1 : 1;

    for (int i = 0; i < aLength; ++i) {
        const int aDigit = a.at(aBegin + i).digitValue();
        const int bDigit = b.at(bBegin + i).digitValue();
        if (aDigit != bDigit)
            return aDigit < bDigit ? -1 : 1;
    }
    return 0;
}

} // namespace

namespace SortState {

namespace {

bool containsDigit(const QString &text)
{
    for (const QChar c : text) {
        if (c.isDigit())
            return true;
    }
    return false;
}

} // namespace

int compareNames(const QString &a, const QString &b)
{
    // The listing is sorted on every load, so the common case — two names with
    // no number in them — must stay as cheap as a plain case-insensitive
    // compare. Only when a digit is present is the slower numeric walk worth
    // its extra passes.
    if (!containsDigit(a) && !containsDigit(b)) {
        const int folded = QString::compare(a, b, Qt::CaseInsensitive);
        if (folded != 0)
            return folded;
        const int exact = QString::compare(a, b, Qt::CaseSensitive);
        return exact < 0 ? -1 : (exact > 0 ? 1 : 0);
    }

    int i = 0;
    int j = 0;

    while (i < a.size() && j < b.size()) {
        const QChar aChar = a.at(i);
        const QChar bChar = b.at(j);

        if (aChar.isDigit() && bChar.isDigit()) {
            int aEnd = i;
            while (aEnd < a.size() && a.at(aEnd).isDigit())
                ++aEnd;
            int bEnd = j;
            while (bEnd < b.size() && b.at(bEnd).isDigit())
                ++bEnd;

            const int numeric = compareDigitRuns(a, i, aEnd, b, j, bEnd);
            if (numeric != 0)
                return numeric;

            // "2" and "02" are the same number: the one written with fewer
            // digits goes first, which keeps the order total.
            const int aDigits = aEnd - i;
            const int bDigits = bEnd - j;
            if (aDigits != bDigits)
                return aDigits < bDigits ? -1 : 1;

            i = aEnd;
            j = bEnd;
            continue;
        }

        const QChar aFolded = aChar.toCaseFolded();
        const QChar bFolded = bChar.toCaseFolded();
        if (aFolded != bFolded)
            return aFolded < bFolded ? -1 : 1;

        ++i;
        ++j;
    }

    if (i < a.size())
        return 1;
    if (j < b.size())
        return -1;

    // Same letters in the same places: settle the case difference itself, so
    // two names that differ only in case have one stable order.
    const int exact = QString::compare(a, b, Qt::CaseSensitive);
    return exact < 0 ? -1 : (exact > 0 ? 1 : 0);
}

bool isValidColumn(int column)
{
    return column >= NameColumn && column < ColumnCount;
}

QString typeKey(const QString &name)
{
    const int dot = name.lastIndexOf(QLatin1Char('.'));
    if (dot <= 0 || dot == name.size() - 1)
        return QString();
    return name.mid(dot + 1).toCaseFolded();
}

int compareTypes(const QString &a, const QString &b)
{
    // The suffix is compared in place. typeKey() would build two temporary
    // strings for every comparison, and a 100,000-entry folder makes about 3.4
    // million of them: that allocation was the whole cost of this sort, 330 ms
    // against 74 ms to sort the same rows by date.
    const int aDot = a.lastIndexOf(QLatin1Char('.'));
    const int bDot = b.lastIndexOf(QLatin1Char('.'));
    const bool aHasType = aDot > 0 && aDot < a.size() - 1;
    const bool bHasType = bDot > 0 && bDot < b.size() - 1;
    if (!aHasType || !bHasType)
        return aHasType ? 1 : (bHasType ? -1 : 0);

    int i = aDot + 1;
    int j = bDot + 1;
    while (i < a.size() && j < b.size()) {
        const QChar aChar = a.at(i).toCaseFolded();
        const QChar bChar = b.at(j).toCaseFolded();
        if (aChar != bChar)
            return aChar < bChar ? -1 : 1;
        ++i;
        ++j;
    }
    if (i < a.size())
        return 1;
    if (j < b.size())
        return -1;
    return 0;
}

int columnFromName(const QString &name)
{
    const QString key = normalized(name);
    if (key == QLatin1String("name"))
        return NameColumn;
    if (key == QLatin1String("size") || key == QLatin1String("bytes"))
        return SizeColumn;
    if (key == QLatin1String("modified") || key == QLatin1String("date")
        || key == QLatin1String("mtime"))
        return DateColumn;
    if (key == QLatin1String("type") || key == QLatin1String("kind")
        || key == QLatin1String("extension") || key == QLatin1String("ext"))
        return TypeColumn;
    return -1;
}

QString name(int column)
{
    switch (column) {
    case SizeColumn:
        return QStringLiteral("size");
    case DateColumn:
        return QStringLiteral("modified");
    case TypeColumn:
        return QStringLiteral("type");
    case NameColumn:
    default:
        return QStringLiteral("name");
    }
}

QString orderName(Qt::SortOrder order)
{
    return order == Qt::DescendingOrder ? QStringLiteral("descending")
                                        : QStringLiteral("ascending");
}

bool orderFromName(const QString &name, Qt::SortOrder *order)
{
    const QString key = normalized(name);
    if (key == QLatin1String("ascending") || key == QLatin1String("asc")
        || key == QLatin1String("a") || key == QLatin1String("0")) {
        if (order)
            *order = Qt::AscendingOrder;
        return true;
    }
    if (key == QLatin1String("descending") || key == QLatin1String("desc")
        || key == QLatin1String("d") || key == QLatin1String("1")) {
        if (order)
            *order = Qt::DescendingOrder;
        return true;
    }
    return false;
}

State load()
{
    const QSettings settings;
    State state;

    const QVariant storedColumn = settings.value(QStringLiteral("view/sortColumn"));
    bool numeric = false;
    const int number = storedColumn.toInt(&numeric);
    if (numeric) {
        state.column = number;
    } else {
        const int named = columnFromName(storedColumn.toString());
        if (named >= 0)
            state.column = named;
    }
    if (!isValidColumn(state.column))
        state.column = NameColumn;

    Qt::SortOrder storedOrder = Qt::AscendingOrder;
    if (orderFromName(settings.value(QStringLiteral("view/sortOrder")).toString(), &storedOrder))
        state.order = storedOrder;

    return state;
}

QString title(int column)
{
    switch (column) {
    case SizeColumn:
        return translated("size");
    case DateColumn:
        return translated("modified");
    case TypeColumn:
        return translated("type");
    case NameColumn:
    default:
        return translated("name");
    }
}

QString orderTitle(Qt::SortOrder order)
{
    return order == Qt::DescendingOrder ? translated("descending")
                                        : translated("ascending");
}

QString describe(const State &state)
{
    return QStringLiteral("%1, %2").arg(title(state.column), orderTitle(state.order));
}

QString indicator(const State &state)
{
    return QStringLiteral("%1 %2").arg(title(state.column),
                                       state.order == Qt::AscendingOrder
                                           ? QStringLiteral("↑")
                                           : QStringLiteral("↓"));
}

} // namespace SortState
