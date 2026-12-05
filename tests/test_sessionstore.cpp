#include <QtTest/QtTest>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include "sessionstore.h"

class TestSessionStore : public QObject
{
    Q_OBJECT
private slots:
    void twoTabsRoundTrip();
    void perPanelStateRoundTrip();
    void truncatedSessionRejected();
    void missingFoldersSkipped();
    void unknownKindSkipped();
    void currentIndexClamped();
    void toggleUsesOnlyRealBooleans();
    void emptySessionHasNoValue();
};

void TestSessionStore::twoTabsRoundTrip()
{
    SessionStore::Session session;
    session.tabs = {{QStringLiteral("file:///a"), QStringLiteral("file:///b"), false},
                    {QStringLiteral("file:///c"), QStringLiteral("file:///d"), true}};
    session.current = 1;

    const QString text = SessionStore::serialize(session);
    QVERIFY(!text.isEmpty());

    SessionStore::Session read;
    QVERIFY(SessionStore::deserialize(text, &read));
    QCOMPARE(read.tabs.size(), 2);
    QCOMPARE(read.current, 1);
    QCOMPARE(read.tabs.at(0).source, QStringLiteral("file:///a"));
    QCOMPARE(read.tabs.at(0).dest, QStringLiteral("file:///b"));
    QVERIFY(!read.tabs.at(0).destActive);
    QVERIFY(read.tabs.at(1).destActive);
}

void TestSessionStore::truncatedSessionRejected()
{
    SessionStore::Session session;
    session.tabs = {{QStringLiteral("file:///a"), QStringLiteral("file:///b"), false}};

    QVERIFY(!SessionStore::deserialize(QStringLiteral("{\"tabs\":["), &session));
    QVERIFY(!SessionStore::deserialize(QString(), &session));
    QVERIFY(!SessionStore::deserialize(QStringLiteral("[]"), &session));
    QVERIFY(!SessionStore::deserialize(QStringLiteral("{\"tabs\":[]}"), &session));
    // A session without a tab list is an older value, not an empty session.
    QVERIFY(!SessionStore::deserialize(QStringLiteral("{\"current\":0}"), &session));
}

void TestSessionStore::missingFoldersSkipped()
{
    SessionStore::Session session;
    session.tabs = {{QStringLiteral("file:///a"), QString(), false},
                    {QString(), QStringLiteral("file:///b"), false},
                    {QStringLiteral("file:///c"), QStringLiteral("file:///d"), false},
                    {QStringLiteral("file:///e"), QStringLiteral("file:///f"), false}};

    SessionStore::Session read;
    QVERIFY(SessionStore::deserialize(SessionStore::serialize(session), &read));
    QCOMPARE(read.tabs.size(), 2);
    QCOMPARE(read.tabs.at(0).source, QStringLiteral("file:///c"));
    QCOMPARE(read.tabs.at(1).source, QStringLiteral("file:///e"));
}

void TestSessionStore::unknownKindSkipped()
{
    QJsonArray tabs;
    QJsonObject browser;
    browser.insert(QStringLiteral("source"), QStringLiteral("file:///a"));
    browser.insert(QStringLiteral("dest"), QStringLiteral("file:///b"));
    browser.insert(QStringLiteral("kind"), QStringLiteral("browser"));
    tabs.append(browser);
    QJsonObject folder;
    folder.insert(QStringLiteral("source"), QStringLiteral("file:///c"));
    folder.insert(QStringLiteral("dest"), QStringLiteral("file:///d"));
    folder.insert(QStringLiteral("kind"), QStringLiteral("folder"));
    tabs.append(folder);
    QJsonObject root;
    root.insert(QStringLiteral("tabs"), tabs);

    SessionStore::Session read;
    QVERIFY(SessionStore::deserialize(
        QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact)), &read));
    QCOMPARE(read.tabs.size(), 1);
    QCOMPARE(read.tabs.first().source, QStringLiteral("file:///c"));
}

void TestSessionStore::currentIndexClamped()
{
    SessionStore::Session session;
    session.tabs = {{QStringLiteral("file:///a"), QStringLiteral("file:///b"), false}};
    session.current = 9;

    SessionStore::Session read;
    QVERIFY(SessionStore::deserialize(SessionStore::serialize(session), &read));
    QCOMPARE(read.current, 0);

    QJsonArray tabs;
    QJsonObject first;
    first.insert(QStringLiteral("source"), QStringLiteral("file:///a"));
    first.insert(QStringLiteral("dest"), QStringLiteral("file:///b"));
    tabs.append(first);
    QJsonObject second;
    second.insert(QStringLiteral("source"), QStringLiteral("file:///c"));
    second.insert(QStringLiteral("dest"), QStringLiteral("file:///d"));
    tabs.append(second);
    QJsonObject root;
    root.insert(QStringLiteral("tabs"), tabs);
    root.insert(QStringLiteral("current"), -3);
    QVERIFY(SessionStore::deserialize(
        QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Compact)), &read));
    QCOMPARE(read.current, 0);
}

void TestSessionStore::toggleUsesOnlyRealBooleans()
{
    QCOMPARE(SessionStore::storedToggle(true, false), true);
    QCOMPARE(SessionStore::storedToggle(false, true), false);
    QCOMPARE(SessionStore::storedToggle(QStringLiteral("true"), false), true);
    QCOMPARE(SessionStore::storedToggle(QStringLiteral("false"), true), false);
    QCOMPARE(SessionStore::storedToggle(QStringLiteral(" 1 "), false), true);
    QCOMPARE(SessionStore::storedToggle(0, true), false);
    QCOMPARE(SessionStore::storedToggle(2, false), true);

    // Missing, empty and invalid values fall back to the caller's default.
    QCOMPARE(SessionStore::storedToggle(QVariant(), true), true);
    QCOMPARE(SessionStore::storedToggle(QString(), false), false);
    QCOMPARE(SessionStore::storedToggle(QStringLiteral("maybe"), true), true);
    QCOMPARE(SessionStore::storedToggle(QStringLiteral("maybe"), false), false);
}

void TestSessionStore::emptySessionHasNoValue()
{
    SessionStore::Session session;
    session.tabs = {{QString(), QString(), false}};
    QVERIFY(SessionStore::serialize(session).isEmpty());
}

void TestSessionStore::perPanelStateRoundTrip()
{
    SessionStore::Session session;
    SessionStore::Tab tab;
    tab.source = QStringLiteral("file:///a");
    tab.dest = QStringLiteral("file:///b");
    tab.sourceFilter = QStringLiteral("*.txt");
    tab.destFilter = QStringLiteral("report");
    tab.sourceSelection = {QStringLiteral("one.txt"), QStringLiteral("two.txt")};
    tab.destSelection = {QStringLiteral("out.pdf")};
    tab.sourceScroll = 120;
    tab.destScroll = 0;
    tab.destActive = true;
    session.tabs = {tab};
    session.current = 0;

    const QString text = SessionStore::serialize(session);
    QVERIFY(!text.isEmpty());

    SessionStore::Session read;
    QVERIFY(SessionStore::deserialize(text, &read));
    QCOMPARE(read.tabs.size(), 1);
    QCOMPARE(read.tabs.at(0).sourceFilter, QStringLiteral("*.txt"));
    QCOMPARE(read.tabs.at(0).destFilter, QStringLiteral("report"));
    QCOMPARE(read.tabs.at(0).sourceSelection, tab.sourceSelection);
    QCOMPARE(read.tabs.at(0).destSelection, tab.destSelection);
    QCOMPARE(read.tabs.at(0).sourceScroll, 120);
    QCOMPARE(read.tabs.at(0).destScroll, 0);

    // Older sessions without these fields still deserialize with defaults.
    QJsonObject legacy;
    QJsonArray tabs;
    QJsonObject t;
    t.insert(QStringLiteral("source"), QStringLiteral("file:///x"));
    t.insert(QStringLiteral("dest"), QStringLiteral("file:///y"));
    tabs.append(t);
    legacy.insert(QStringLiteral("tabs"), tabs);
    SessionStore::Session old;
    QVERIFY(SessionStore::deserialize(
        QString::fromUtf8(QJsonDocument(legacy).toJson(QJsonDocument::Compact)), &old));
    QVERIFY(old.tabs.at(0).sourceFilter.isEmpty());
    QVERIFY(old.tabs.at(0).sourceSelection.isEmpty());
    QCOMPARE(old.tabs.at(0).sourceScroll, 0);
}

QTEST_MAIN(TestSessionStore)
#include "test_sessionstore.moc"
