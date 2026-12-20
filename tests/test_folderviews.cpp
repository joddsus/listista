#include <QtTest/QtTest>

#include <QSettings>
#include <QTemporaryDir>

#include "folderviews.h"

// The view memory is what makes "Remember this folder's view" honest: a folder
// must keep its own mode across a restart, an unrelated folder must follow the
// default, and a record that no longer parses must never be believed.
class TestFolderViews : public QObject
{
    Q_OBJECT
private slots:
    void initTestCase();
    void init();
    void namesRoundTrip();
    void sizeNamesAreTolerated();
    void unknownNamesAreRejected();
    void defaultIsDetailsWithNoSettings();
    void rememberedModeWinsOverTheDefault();
    void forgettingRestoresTheDefault();
    void unreadableRecordIsTreatedAsAbsent();
    void legacyGlobalIconSettingIsHonoured();
    void legacyPerFolderFlagIsHonouredThenReplaced();
    void typedPathAndFileUriNameOneFolder();
    void emptyLocationIsNeverStored();
    void archiveLocationHasOneSettingsGroup();
    void defaultModeSurvivesAFreshRead();

private:
    QTemporaryDir m_config;
};

void TestFolderViews::initTestCase()
{
    QVERIFY(m_config.isValid());
    // Everything this module writes must land in this test's own file, never in
    // the developer's real configuration.
    QCoreApplication::setOrganizationName(QStringLiteral("LististaTest"));
    QCoreApplication::setApplicationName(QStringLiteral("FolderViewsTest"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_config.path());
}

void TestFolderViews::init()
{
    QSettings settings;
    settings.clear();
    settings.sync();
}

void TestFolderViews::namesRoundTrip()
{
    const QVector<FolderViews::Mode> modes = {
        FolderViews::Mode::Details, FolderViews::Mode::Icons, FolderViews::Mode::LargeIcons,
        FolderViews::Mode::Thumbnails, FolderViews::Mode::Miller};
    QStringList names;
    for (FolderViews::Mode mode : modes) {
        FolderViews::Mode parsed = FolderViews::Mode::Details;
        QVERIFY2(FolderViews::fromName(FolderViews::name(mode), &parsed),
                 qPrintable(FolderViews::name(mode)));
        QCOMPARE(int(parsed), int(mode));
        names.append(FolderViews::name(mode));
    }
    // Every mode has its own settings value; a shared name would make two modes
    // load as the same one.
    const QSet<QString> unique(names.cbegin(), names.cend());
    QCOMPARE(unique.size(), modes.size());
    QCOMPARE(FolderViews::name(FolderViews::Mode::Details), QStringLiteral("details"));
    QCOMPARE(FolderViews::name(FolderViews::Mode::Icons), QStringLiteral("icons"));
    QCOMPARE(FolderViews::name(FolderViews::Mode::LargeIcons), QStringLiteral("large-icons"));
    QCOMPARE(FolderViews::name(FolderViews::Mode::Thumbnails), QStringLiteral("thumbnails"));
    QCOMPARE(FolderViews::name(FolderViews::Mode::Miller), QStringLiteral("miller"));
}

void TestFolderViews::sizeNamesAreTolerated()
{
    // A hand-edited setting may spell the two grids differently; all of these
    // name the large-icon grid.
    const QStringList forms = {QStringLiteral("large-icons"), QStringLiteral("large icons"),
                               QStringLiteral("largeIcons"), QStringLiteral("Large_Icons"),
                               QStringLiteral(" LARGEICONS ")};
    for (const QString &form : forms) {
        FolderViews::Mode parsed = FolderViews::Mode::Details;
        QVERIFY2(FolderViews::fromName(form, &parsed), qPrintable(form));
        QCOMPARE(int(parsed), int(FolderViews::Mode::LargeIcons));
    }
    FolderViews::Mode parsed = FolderViews::Mode::Details;
    QVERIFY(FolderViews::fromName(QStringLiteral("THUMBNAILS"), &parsed));
    QCOMPARE(int(parsed), int(FolderViews::Mode::Thumbnails));
}

void TestFolderViews::unknownNamesAreRejected()
{
    FolderViews::Mode parsed = FolderViews::Mode::Miller;
    QVERIFY(!FolderViews::fromName(QString(), &parsed));
    QVERIFY(!FolderViews::fromName(QStringLiteral("grid"), &parsed));
    QVERIFY(!FolderViews::fromName(QStringLiteral("details x"), &parsed));
    QVERIFY(!FolderViews::fromName(QStringLiteral("largeicon"), &parsed));
    QVERIFY(!FolderViews::fromName(QStringLiteral("thumbnail"), &parsed));
    // A rejected name must not leave a half-written mode behind.
    QCOMPARE(int(parsed), int(FolderViews::Mode::Miller));
    // Case and surrounding spaces are tolerable for a hand-edited setting.
    QVERIFY(FolderViews::fromName(QStringLiteral("  Miller "), &parsed));
    QCOMPARE(int(parsed), int(FolderViews::Mode::Miller));
}

void TestFolderViews::defaultIsDetailsWithNoSettings()
{
    QCOMPARE(int(FolderViews::defaultMode()), int(FolderViews::Mode::Details));
    FolderViews::Mode stored = FolderViews::Mode::Miller;
    QVERIFY(!FolderViews::storedMode(QStringLiteral("file:///tmp/plain"), &stored));
    QCOMPARE(int(FolderViews::modeFor(QStringLiteral("file:///tmp/plain"))),
             int(FolderViews::Mode::Details));
}

void TestFolderViews::rememberedModeWinsOverTheDefault()
{
    const QString uri = QStringLiteral("file:///tmp/photos");
    FolderViews::setDefaultMode(FolderViews::Mode::Details);
    FolderViews::remember(uri, FolderViews::Mode::Icons);

    FolderViews::Mode stored = FolderViews::Mode::Details;
    QVERIFY(FolderViews::storedMode(uri, &stored));
    QCOMPARE(int(stored), int(FolderViews::Mode::Icons));
    QCOMPARE(int(FolderViews::modeFor(uri)), int(FolderViews::Mode::Icons));

    // Remembering again replaces the record instead of adding a second one.
    FolderViews::remember(uri, FolderViews::Mode::Miller);
    QCOMPARE(int(FolderViews::modeFor(uri)), int(FolderViews::Mode::Miller));
    QSettings settings;
    // One record, updated in place: no second key appeared for the same folder.
    QCOMPARE(settings.allKeys().filter(FolderViews::settingsKey(uri)).size(), 1);
    QCOMPARE(settings.value(FolderViews::settingsKey(uri)).toString(),
             QStringLiteral("miller"));

    // A folder with no record still follows the default.
    QCOMPARE(int(FolderViews::modeFor(QStringLiteral("file:///tmp/other"))),
             int(FolderViews::Mode::Details));
}

void TestFolderViews::forgettingRestoresTheDefault()
{
    const QString uri = QStringLiteral("file:///tmp/video");
    FolderViews::setDefaultMode(FolderViews::Mode::Icons);
    FolderViews::remember(uri, FolderViews::Mode::Details);
    QCOMPARE(int(FolderViews::modeFor(uri)), int(FolderViews::Mode::Details));

    QVERIFY(FolderViews::forget(uri));
    QCOMPARE(int(FolderViews::modeFor(uri)), int(FolderViews::Mode::Icons));

    // Forgetting twice is not a failure, but it must say nothing was removed.
    QVERIFY(!FolderViews::forget(uri));
    QVERIFY(!FolderViews::forget(QString()));
}

void TestFolderViews::unreadableRecordIsTreatedAsAbsent()
{
    const QString uri = QStringLiteral("file:///tmp/broken");
    QSettings settings;
    settings.setValue(FolderViews::settingsKey(uri), QStringLiteral("grid"));
    settings.setValue(QStringLiteral("view/mode/default"), QStringLiteral("grid"));
    settings.sync();

    FolderViews::Mode stored = FolderViews::Mode::Miller;
    QVERIFY(!FolderViews::storedMode(uri, &stored));
    QCOMPARE(int(FolderViews::defaultMode()), int(FolderViews::Mode::Details));
    QCOMPARE(int(FolderViews::modeFor(uri)), int(FolderViews::Mode::Details));
}

void TestFolderViews::legacyGlobalIconSettingIsHonoured()
{
    // An installation from before this module kept only ui/iconView.
    QSettings settings;
    settings.setValue(QStringLiteral("ui/iconView"), true);
    settings.sync();
    // The old flag meant the 96 px thumbnail grid, which is now Thumbnails.
    QCOMPARE(int(FolderViews::defaultMode()), int(FolderViews::Mode::Thumbnails));

    // An explicit default wins over the old boolean.
    FolderViews::setDefaultMode(FolderViews::Mode::Details);
    QCOMPARE(int(FolderViews::defaultMode()), int(FolderViews::Mode::Details));
}

void TestFolderViews::legacyPerFolderFlagIsHonouredThenReplaced()
{
    const QString uri = QStringLiteral("file:///tmp/legacy");
    QSettings settings;
    settings.setValue(QStringLiteral("view/iconView/") + uri, true);
    settings.sync();

    FolderViews::Mode stored = FolderViews::Mode::Details;
    QVERIFY(FolderViews::storedMode(uri, &stored));
    QCOMPARE(int(stored), int(FolderViews::Mode::Thumbnails));

    // A new record replaces the old flag, and forgetting it must not let the
    // old flag resurface.
    FolderViews::remember(uri, FolderViews::Mode::Details);
    QCOMPARE(int(FolderViews::modeFor(uri)), int(FolderViews::Mode::Details));
    QVERIFY(FolderViews::forget(uri));
    QVERIFY(!FolderViews::storedMode(uri, &stored));
}

void TestFolderViews::typedPathAndFileUriNameOneFolder()
{
    FolderViews::remember(QStringLiteral("/tmp/typed"), FolderViews::Mode::Miller);
    QCOMPARE(int(FolderViews::modeFor(QStringLiteral("file:///tmp/typed"))),
             int(FolderViews::Mode::Miller));
    // A trailing slash is the same folder.
    QCOMPARE(int(FolderViews::modeFor(QStringLiteral("file:///tmp/typed/"))),
             int(FolderViews::Mode::Miller));
    QCOMPARE(int(FolderViews::modeFor(QStringLiteral("/tmp/typed/"))),
             int(FolderViews::Mode::Miller));
    // The filesystem root keeps its slash.
    FolderViews::remember(QStringLiteral("file:///"), FolderViews::Mode::Icons);
    QCOMPARE(int(FolderViews::modeFor(QStringLiteral("file:///"))), int(FolderViews::Mode::Icons));

    // A typed path with legal reserved URL characters names the same folder as
    // its raw file URI; encoding '#' or '%' would give it a separate record.
    const QString reserved = QStringLiteral("/tmp/100% done #1?");
    FolderViews::remember(reserved, FolderViews::Mode::Icons);
    QCOMPARE(int(FolderViews::modeFor(QStringLiteral("file://") + reserved)),
             int(FolderViews::Mode::Icons));
}

void TestFolderViews::emptyLocationIsNeverStored()
{
    FolderViews::remember(QString(), FolderViews::Mode::Icons);
    QSettings settings;
    QVERIFY(settings.allKeys().isEmpty());
    QVERIFY(!FolderViews::forget(QString()));
    // An empty location still answers with the default rather than a stored one.
    FolderViews::setDefaultMode(FolderViews::Mode::Icons);
    QCOMPARE(int(FolderViews::modeFor(QString())), int(FolderViews::Mode::Icons));
}

void TestFolderViews::archiveLocationHasOneSettingsGroup()
{
    const QString uri = QStringLiteral("archive:///tmp/set.tar.gz!folder with space/inner");
    FolderViews::remember(uri, FolderViews::Mode::Icons);
    const QString key = FolderViews::settingsKey(uri);
    QVERIFY2(key.startsWith(QStringLiteral("view/mode/")), qPrintable(key));
    // Everything after the prefix is one group: no raw slashes that QSettings
    // would turn into nested groups, and no spaces that need escaping.
    const QString tail = key.mid(int(QStringLiteral("view/mode/").size()));
    QVERIFY2(!tail.contains(QLatin1Char('/')), qPrintable(tail));
    QVERIFY2(!tail.contains(QLatin1Char(' ')), qPrintable(tail));
    QCOMPARE(int(FolderViews::modeFor(uri)), int(FolderViews::Mode::Icons));
}

void TestFolderViews::defaultModeSurvivesAFreshRead()
{
    FolderViews::setDefaultMode(FolderViews::Mode::Miller);
    {
        // A second settings object with nothing cached must see the same value,
        // which is what a restart does.
        QSettings fresh;
        fresh.sync();
        QCOMPARE(fresh.value(QStringLiteral("view/mode/default")).toString(),
                 QStringLiteral("miller"));
    }
    QCOMPARE(int(FolderViews::defaultMode()), int(FolderViews::Mode::Miller));
}

QTEST_MAIN(TestFolderViews)
#include "test_folderviews.moc"
