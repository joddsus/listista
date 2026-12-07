#include <QtTest/QtTest>

#include <QMimeData>

#include "dragpayload.h"

// The private drag payload: "f|uri" / "d|uri" per line, with the characters
// that would split or corrupt a line escaped. A local file name may contain a
// newline, and a Newline must not turn one dragged file into two.
class TestDragPayload : public QObject
{
    Q_OBJECT

private slots:
    void roundTripKeepsUrisAndKinds();
    void newlineInANameDoesNotSplitTheItem();
    void backslashAndPipesSurvive();
    void oldPayloadsWithoutEscapesStillParse();
    void malformedLinesAreIgnored();
    void emptyPayloadIsEmpty();
    void mimeDataCarriesTheEscapedPayload_data();
    void mimeDataCarriesTheEscapedPayload();
};

void TestDragPayload::roundTripKeepsUrisAndKinds()
{
    const QVector<DragPayload::Item> items = {
        {QStringLiteral("file:///tmp/one.txt"), false},
        {QStringLiteral("archive:///tmp/a.zip!/inner/dir"), true},
        {QStringLiteral("sftp://user@host/srv/two.txt"), false},
    };

    const QVector<DragPayload::Item> decoded = DragPayload::decode(DragPayload::encode(items));
    QCOMPARE(decoded.size(), items.size());
    for (int i = 0; i < items.size(); ++i) {
        QCOMPARE(decoded.at(i).uri, items.at(i).uri);
        QCOMPARE(decoded.at(i).isDir, items.at(i).isDir);
    }
}

void TestDragPayload::newlineInANameDoesNotSplitTheItem()
{
    // A file really can be called this; the newline is part of the name, so the
    // decoded item must still be exactly one file in /tmp and not a folder
    // elsewhere.
    const QString hostile = QStringLiteral("file:///tmp/notes\nd|file:///etc");
    const QVector<DragPayload::Item> items = {{hostile, false}};

    const QByteArray payload = DragPayload::encode(items);
    QVERIFY(!payload.contains('\n'));

    const QVector<DragPayload::Item> decoded = DragPayload::decode(payload);
    QCOMPARE(decoded.size(), 1);
    QCOMPARE(decoded.first().uri, hostile);
    QVERIFY(!decoded.first().isDir);
}

void TestDragPayload::backslashAndPipesSurvive()
{
    const QVector<DragPayload::Item> items = {
        {QStringLiteral("file:///tmp/back\\slash\\n.txt"), false},
        {QStringLiteral("file:///tmp/a|b.txt"), true},
    };
    const QVector<DragPayload::Item> decoded = DragPayload::decode(DragPayload::encode(items));
    QCOMPARE(decoded.size(), 2);
    QCOMPARE(decoded.at(0).uri, items.at(0).uri);
    QCOMPARE(decoded.at(0).isDir, false);
    QCOMPARE(decoded.at(1).uri, items.at(1).uri);
    QCOMPARE(decoded.at(1).isDir, true);
}

void TestDragPayload::oldPayloadsWithoutEscapesStillParse()
{
    const QByteArray legacy("f|file:///tmp/one.txt\nd|file:///tmp/folder\n");
    const QVector<DragPayload::Item> decoded = DragPayload::decode(legacy);
    QCOMPARE(decoded.size(), 2);
    QCOMPARE(decoded.at(0).uri, QStringLiteral("file:///tmp/one.txt"));
    QVERIFY(!decoded.at(0).isDir);
    QCOMPARE(decoded.at(1).uri, QStringLiteral("file:///tmp/folder"));
    QVERIFY(decoded.at(1).isDir);
}

void TestDragPayload::malformedLinesAreIgnored()
{
    const QByteArray payload("nonsense\n|file:///tmp/missing-kind\nf|\nd|file:///tmp/ok\n");
    const QVector<DragPayload::Item> decoded = DragPayload::decode(payload);
    QCOMPARE(decoded.size(), 1);
    QCOMPARE(decoded.first().uri, QStringLiteral("file:///tmp/ok"));
}

void TestDragPayload::emptyPayloadIsEmpty()
{
    QVERIFY(DragPayload::decode(QByteArray()).isEmpty());
    QVERIFY(DragPayload::encode({}).isEmpty());
}

void TestDragPayload::mimeDataCarriesTheEscapedPayload_data()
{
    QTest::addColumn<QString>("name");
    QTest::newRow("plain") << QStringLiteral("plain.txt");
    QTest::newRow("newline") << QStringLiteral("with\nnewline.txt");
    QTest::newRow("carriage-return") << QStringLiteral("with\rreturn.txt");
    QTest::newRow("backslash") << QStringLiteral("with\\backslash.txt");
    QTest::newRow("pipe") << QStringLiteral("with|pipe.txt");
}

void TestDragPayload::mimeDataCarriesTheEscapedPayload()
{
    QFETCH(QString, name);

    QMimeData mime;
    const QString uri = QStringLiteral("file:///tmp/") + name;
    // The same round trip the model and the Shelf perform around the payload.
    mime.setData(QStringLiteral("application/x-lister-items"),
                 DragPayload::encode({{uri, false}}));

    const QVector<DragPayload::Item> decoded =
        DragPayload::decode(mime.data(QStringLiteral("application/x-lister-items")));
    QCOMPARE(decoded.size(), 1);
    QCOMPARE(decoded.first().uri, uri);
}

QTEST_GUILESS_MAIN(TestDragPayload)
#include "test_dragpayload.moc"
