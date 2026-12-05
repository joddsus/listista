#pragma once

#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVector>

// What the window remembers across a restart: every open tab, each side's
// folder, which side was active, and which tab was current. Also reads a stored
// view toggle. Kept free of widgets so a missing, truncated or older session
// can be tested directly.
namespace SessionStore {

struct Tab
{
    QString source;
    QString dest;
    bool destActive = false;
    // Per-panel state restored after the folder has loaded.
    QString sourceFilter;
    QString destFilter;
    QStringList sourceSelection;
    QStringList destSelection;
    int sourceScroll = 0;
    int destScroll = 0;
};

struct Session
{
    QVector<Tab> tabs;
    int current = 0;
};

// The most tabs a stored session may restore. A damaged or hand-edited value
// cannot make the window open a hundred tabs.
int maxTabs();

// One settings value for the whole session. A tab with no folder is dropped
// instead of restored as an empty pane.
QString serialize(const Session &session);

// Returns false when `text` is not a session this build wrote; `session` is then
// left untouched. A tab with no folder, a blank name or a kind this build does
// not know is skipped, and a current index outside the tabs falls back to the
// first one, so one bad entry does not lose the whole session.
bool deserialize(const QString &text, Session *session);

// Reads a stored view toggle. A value that is not a real bool (missing, empty,
// "maybe", a number that is not 0 or 1) falls back to `fallback`, so a
// half-written settings file cannot hide every pane at once.
bool storedToggle(const QVariant &value, bool fallback);

} // namespace SessionStore