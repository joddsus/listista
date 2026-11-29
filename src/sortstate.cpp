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

} // namespace

namespace SortState {

bool isValidColumn(int column)
{
    return column >= NameColumn && column < ColumnCount;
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
    return -1;
}

QString name(int column)
{
    switch (column) {
    case SizeColumn:
        return QStringLiteral("size");
    case DateColumn:
        return QStringLiteral("modified");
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
