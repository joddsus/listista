#include "sessionstore.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>

namespace SessionStore {

namespace {

// The settings value is one bounded string; leave room for the rest of the
// file rather than letting a long session make the whole write fail.
constexpr int kMaxSerializedSize = 60000;

} // namespace

int maxTabs()
{
    return 32;
}

QString serialize(const Session &session)
{
    for (int keep = qMin(session.tabs.size(), maxTabs()); keep > 0; --keep) {
        QJsonArray tabs;
        for (int i = 0; i < keep; ++i) {
            const Tab &tab = session.tabs.at(i);
            if (tab.source.isEmpty() || tab.dest.isEmpty())
                continue;
            QJsonObject object;
            object.insert(QStringLiteral("source"), tab.source);
            object.insert(QStringLiteral("dest"), tab.dest);
            object.insert(QStringLiteral("active"),
                           tab.destActive ? QStringLiteral("dest") : QStringLiteral("source"));
            if (!tab.sourceFilter.isEmpty())
                object.insert(QStringLiteral("sourceFilter"), tab.sourceFilter);
            if (!tab.destFilter.isEmpty())
                object.insert(QStringLiteral("destFilter"), tab.destFilter);
            if (!tab.sourceSelection.isEmpty()) {
                QJsonArray sel;
                for (const QString &name : tab.sourceSelection)
                    sel.append(name);
                object.insert(QStringLiteral("sourceSelection"), sel);
            }
            if (!tab.destSelection.isEmpty()) {
                QJsonArray sel;
                for (const QString &name : tab.destSelection)
                    sel.append(name);
                object.insert(QStringLiteral("destSelection"), sel);
            }
            if (tab.sourceScroll != 0)
                object.insert(QStringLiteral("sourceScroll"), tab.sourceScroll);
            if (tab.destScroll != 0)
                object.insert(QStringLiteral("destScroll"), tab.destScroll);
            tabs.append(object);
        }
        if (tabs.isEmpty())
            return {};

        QJsonObject root;
        root.insert(QStringLiteral("version"), 1);
        root.insert(QStringLiteral("tabs"), tabs);
        root.insert(QStringLiteral("current"), qBound(0, session.current, int(tabs.size()) - 1));

        const QString text
            = QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact));
        // Never drop a tab to make room: an overlong value would be refused by
        // the writer and the session would be forgotten entirely.
        if (text.size() <= kMaxSerializedSize)
            return text;
    }
    return {};
}

bool deserialize(const QString &text, Session *session)
{
    if (!session || text.isEmpty())
        return false;

    const QJsonDocument document = QJsonDocument::fromJson(text.toUtf8());
    if (!document.isObject())
        return false;

    const QJsonObject root = document.object();
    const QJsonValue tabsValue = root.value(QStringLiteral("tabs"));
    if (!tabsValue.isArray())
        return false;

    Session result;
    const QJsonArray tabs = tabsValue.toArray();
    for (const QJsonValue &value : tabs) {
        if (result.tabs.size() >= maxTabs())
            break;
        if (!value.isObject())
            continue;

        const QJsonObject object = value.toObject();
        // A kind this build does not know (a newer build's tab) is skipped
        // instead of being restored as a blank pane.
        const QJsonValue kind = object.value(QStringLiteral("kind"));
        if (kind.isString() && kind.toString() != QLatin1String("folder"))
            continue;

        Tab tab;
        tab.source = object.value(QStringLiteral("source")).toString();
        tab.dest = object.value(QStringLiteral("dest")).toString();
        if (tab.source.isEmpty() || tab.dest.isEmpty())
            continue;

        tab.destActive
            = object.value(QStringLiteral("active")).toString() == QLatin1String("dest");

        tab.sourceFilter = object.value(QStringLiteral("sourceFilter")).toString();
        tab.destFilter = object.value(QStringLiteral("destFilter")).toString();

        const QJsonValue srcSel = object.value(QStringLiteral("sourceSelection"));
        if (srcSel.isArray()) {
            for (const QJsonValue &v : srcSel.toArray())
                if (v.isString())
                    tab.sourceSelection.append(v.toString());
        }
        const QJsonValue dstSel = object.value(QStringLiteral("destSelection"));
        if (dstSel.isArray()) {
            for (const QJsonValue &v : dstSel.toArray())
                if (v.isString())
                    tab.destSelection.append(v.toString());
        }

        tab.sourceScroll = object.value(QStringLiteral("sourceScroll")).toInt(0);
        tab.destScroll = object.value(QStringLiteral("destScroll")).toInt(0);

        result.tabs.append(tab);
    }

    if (result.tabs.isEmpty())
        return false;

    const int current = root.value(QStringLiteral("current")).toInt(0);
    result.current = qBound(0, current, int(result.tabs.size()) - 1);

    *session = result;
    return true;
}

bool storedToggle(const QVariant &value, bool fallback)
{
    switch (value.typeId()) {
    case QMetaType::Bool:
        return value.toBool();
    case QMetaType::Int:
    case QMetaType::UInt:
    case QMetaType::LongLong:
    case QMetaType::ULongLong:
        return value.toLongLong() != 0;
    case QMetaType::QString: {
        const QString text = value.toString().trimmed().toLower();
        if (text == QLatin1String("true") || text == QLatin1String("1"))
            return true;
        if (text == QLatin1String("false") || text == QLatin1String("0"))
            return false;
        break;
    }
    default:
        break;
    }
    // Missing, empty, "maybe" or an unexpected type: the caller's default is
    // the workspace's own layout, not "everything hidden".
    return fallback;
}

} // namespace SessionStore
