#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>

// The private MIME payload a Listista lister, the Shelf and the window's drop
// handler exchange: "application/x-lister-items".
//
// One item per line, `f|uri` or `d|uri`. A URI itself can never contain a
// newline, but a *name* can: `file:///tmp/a\nb` is a legal local file. A line
// per item would then turn one entry into two, and the second one would be
// parsed as whatever its name says ("d|file:///etc" is a folder elsewhere).
// Backslash, newline and carriage return are therefore escaped inside each
// line, and unescaped when the payload is read. Old payloads contain none of
// those characters, so they still parse unchanged.
//
// Header-only: both the model and the Shelf use it, and every test that links
// either one would otherwise have to add another source file.
namespace DragPayload {

struct Item
{
    QString uri;
    bool isDir = false;
};

inline QString escape(const QString &text)
{
    QString escaped;
    escaped.reserve(text.size());
    for (const QChar c : text) {
        if (c == QLatin1Char('\\'))
            escaped.append(QStringLiteral("\\\\"));
        else if (c == QLatin1Char('\n'))
            escaped.append(QStringLiteral("\\n"));
        else if (c == QLatin1Char('\r'))
            escaped.append(QStringLiteral("\\r"));
        else
            escaped.append(c);
    }
    return escaped;
}

// Unknown escapes are kept as they are instead of being dropped, so a name that
// happens to contain a backslash travels unchanged.
inline QString unescape(const QString &text)
{
    QString plain;
    plain.reserve(text.size());
    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (c != QLatin1Char('\\') || i + 1 >= text.size()) {
            plain.append(c);
            continue;
        }
        const QChar next = text.at(i + 1);
        if (next == QLatin1Char('\\')) {
            plain.append(QLatin1Char('\\'));
            ++i;
        } else if (next == QLatin1Char('n')) {
            plain.append(QLatin1Char('\n'));
            ++i;
        } else if (next == QLatin1Char('r')) {
            plain.append(QLatin1Char('\r'));
            ++i;
        } else {
            plain.append(c);
        }
    }
    return plain;
}

inline QByteArray encode(const QVector<Item> &items)
{
    QStringList lines;
    lines.reserve(items.size());
    for (const Item &item : items) {
        if (item.uri.isEmpty())
            continue;
        lines.append((item.isDir ? QStringLiteral("d|") : QStringLiteral("f|")) + escape(item.uri));
    }
    return lines.join(QLatin1Char('\n')).toUtf8();
}

inline QVector<Item> decode(const QByteArray &payload)
{
    QVector<Item> items;
    if (payload.isEmpty())
        return items;

    const QStringList lines = QString::fromUtf8(payload).split(QLatin1Char('\n'),
                                                               Qt::SkipEmptyParts);
    items.reserve(lines.size());
    for (const QString &line : lines) {
        const int bar = line.indexOf(QLatin1Char('|'));
        if (bar < 1)
            continue;
        const QString uri = unescape(line.mid(bar + 1));
        if (uri.isEmpty())
            continue;
        Item item;
        item.isDir = line.left(bar) == QLatin1String("d");
        item.uri = uri;
        items.append(item);
    }
    return items;
}

} // namespace DragPayload
