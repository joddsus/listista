#include "duplicatefinder.h"

#include <QtTest>
#include <QFile>
#include <QTemporaryDir>

#if defined(Q_OS_UNIX)
#include <fcntl.h>
#include <unistd.h>
#endif

class TestDuplicateFinder : public QObject
{
    Q_OBJECT

private slots:
    void noDuplicates()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QFile f(dir.filePath(QStringLiteral("a.txt")));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("one");
        f.close();
        QFile f2(dir.filePath(QStringLiteral("b.txt")));
        QVERIFY(f2.open(QIODevice::WriteOnly));
        f2.write("two");
        f2.close();

        const auto groups = DuplicateFinder::findDuplicates(dir.path());
        QVERIFY(groups.isEmpty());
    }

    void findsDuplicates()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const QString &name : {QStringLiteral("a.txt"), QStringLiteral("b.txt")}) {
            QFile f(dir.filePath(name));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("same content");
            f.close();
        }
        QFile f3(dir.filePath(QStringLiteral("c.txt")));
        QVERIFY(f3.open(QIODevice::WriteOnly));
        f3.write("different");
        f3.close();

        const auto groups = DuplicateFinder::findDuplicates(dir.path());
        QCOMPARE(groups.size(), 1);
        QCOMPARE(groups.at(0).paths.size(), 2);
    }

    void ignoresSmallFiles()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        for (const QString &name : {QStringLiteral("a.txt"), QStringLiteral("b.txt")}) {
            QFile f(dir.filePath(name));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("x");
            f.close();
        }

        const auto groups = DuplicateFinder::findDuplicates(dir.path(), 100);
        QVERIFY(groups.isEmpty());
    }
    void findsDuplicatesWithARawName()
    {
#if !defined(Q_OS_UNIX)
        QSKIP("Windows has no byte-only file names");
#else
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QFile plain(dir.filePath(QStringLiteral("plain.txt")));
        QVERIFY(plain.open(QIODevice::WriteOnly));
        plain.write("same content");
        plain.close();
        const QByteArray raw = QFile::encodeName(dir.path()) + QByteArrayLiteral("/raw-\xff.txt");
        const int fd = ::open(raw.constData(), O_WRONLY | O_CREAT | O_EXCL, 0644);
        if (fd < 0)
            QSKIP("this filesystem does not accept a name that is not valid UTF-8");
        QCOMPARE(::write(fd, "same content", 12), 12);
        ::close(fd);

        const auto groups = DuplicateFinder::findDuplicates(dir.path());
        QCOMPARE(groups.size(), 1);
        const DuplicateFinder::Group group = groups.first();
        QCOMPARE(group.paths.size(), 2);
        QCOMPARE(group.rawPaths.size(), group.paths.size());
        bool sawRaw = false;
        for (int i = 0; i < group.paths.size(); ++i) {
            QVERIFY2(::access(group.rawPaths.at(i).constData(), F_OK) == 0,
                     "a duplicate path cannot open its file");
            if (group.rawPaths.at(i) == raw) {
                sawRaw = true;
                QVERIFY(group.paths.at(i).contains(QStringLiteral("raw-\\xFF.txt")));
            }
        }
        QVERIFY2(sawRaw, "the group dropped the name that is not valid UTF-8");
        ::unlink(raw.constData());
#endif
    }
};

QTEST_MAIN(TestDuplicateFinder)
#include "test_duplicatefinder.moc"