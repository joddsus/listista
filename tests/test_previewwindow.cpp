#include <QtTest/QtTest>

#include <QClipboard>
#include <QCryptographicHash>
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QAbstractButton>
#include <QImage>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPixmap>
#include <QPointer>
#include <QSettings>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>

#include <QThread>

#include <atomic>
#include <functional>
#include <memory>

#include "command.h"
#include "dirmodel.h"
#include "fileops.h"
#include "listerview.h"
#include "mainwindow.h"
#include "operationdialog.h"
#include "panel.h"
#include "rawname.h"
#include "recoverybin.h"
#include "testplatform.h"
#include "vfs.h"
#include "vfs_archive.h"
#include "vfs_local.h"

#include <archive.h>
#include <archive_entry.h>

#if defined(Q_OS_UNIX)
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace {

bool writeFile(const QString &path, const QByteArray &data)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    const bool written = file.write(data) == data.size();
    file.close();
    return written;
}

QLabel *previewOf(Panel *panel)
{
    return panel ? panel->findChild<QLabel *>(QStringLiteral("previewPane")) : nullptr;
}

QString previewText(Panel *panel)
{
    QLabel *pane = previewOf(panel);
    return pane ? pane->text() : QString();
}

int rowOf(Panel *panel, const QString &name)
{
    for (int row = 0; row < panel->model()->rowCount(); ++row) {
        if (panel->model()->index(row, 0).data(Qt::DisplayRole).toString() == name)
            return row;
    }
    return -1;
}

void selectRow(Panel *panel, int row)
{
    QVERIFY(row >= 0);
    panel->view()->selectionModel()->select(panel->model()->index(row, 0),
                                            QItemSelectionModel::ClearAndSelect);
    panel->view()->setCurrentIndex(panel->model()->index(row, 0));
}

void runCommand(const QString &id)
{
    CommandContext context;
    QVERIFY(CommandRegistry::instance().run(id, context));
}

// Qt cannot name a file whose name is not valid UTF-8, so the byte-level
// checks in this suite read and create those files through the system calls.
// The rename command asks for the new name in a modal box. This answers it from
// inside its own event loop, so the production command runs whole and no test
// calls its steps in its place.
void answerNextRename(const QString &name)
{
    QTimer::singleShot(0, [name]() {
        for (QWidget *widget : QApplication::topLevelWidgets()) {
            if (auto *dialog = qobject_cast<QInputDialog *>(widget)) {
                dialog->setTextValue(name);
                dialog->accept();
                return;
            }
        }
    });
}

// The empty-trash and empty-bin commands ask a yes/no question first. This
// answers it from inside the question's own event loop.
void answerNextQuestion()
{
    QTimer::singleShot(0, []() {
        for (QWidget *widget : QApplication::topLevelWidgets()) {
            if (auto *box = qobject_cast<QMessageBox *>(widget)) {
                if (QAbstractButton *yes = box->button(QMessageBox::Yes))
                    yes->click();
                else
                    box->accept();
                return;
            }
        }
    });
}

// An existing destination is answered by the ordinary transfer's own conflict
// box. The question comes from the transfer worker, so it can appear after the
// command returns; this clicks the button with `label` whenever the box shows
// up. A box it cannot answer is released with Abort, so a broken question fails
// the case instead of hanging the suite.
void answerNextConflict(const QString &label)
{
    auto attempts = std::make_shared<int>(500);
    auto tick = std::make_shared<std::function<void()>>();
    *tick = [label, attempts, tick]() {
        if (--*attempts <= 0)
            return;
        QMessageBox *box = nullptr;
        for (QWidget *widget : QApplication::topLevelWidgets()) {
            auto *candidate = qobject_cast<QMessageBox *>(widget);
            if (candidate && candidate->windowTitle() == QStringLiteral("File already exists"))
                box = candidate;
        }
        if (!box) {
            QTimer::singleShot(20, *tick);
            return;
        }
        QAbstractButton *wanted = nullptr;
        QAbstractButton *release = nullptr;
        for (QAbstractButton *button : box->buttons()) {
            if (button->text() == label)
                wanted = button;
            if (button->text() == QStringLiteral("Abort"))
                release = button;
        }
        if (wanted) {
            wanted->click();
            return;
        }
        if (release) {
            release->click();
            return;
        }
        QTimer::singleShot(20, *tick);
    };
    QTimer::singleShot(0, *tick);
}

// The names in `folder`, exactly as the folder holds them. QDir drops a name
// that is not valid UTF-8, so a count of the destination is read with readdir.
QVector<QByteArray> rawNamesIn(const QString &folder)
{
    QVector<QByteArray> names;
#if defined(Q_OS_UNIX)
    if (DIR *handle = ::opendir(QFile::encodeName(folder).constData())) {
        while (const dirent *item = ::readdir(handle)) {
            const QByteArray name(item->d_name);
            if (name != "." && name != "..")
                names.append(name);
        }
        ::closedir(handle);
    }
#else
    Q_UNUSED(folder)
#endif
    return names;
}

QByteArray readRawBytes(const QByteArray &path)
{
    QByteArray data;
#if defined(Q_OS_UNIX)
    const int fd = ::open(path.constData(), O_RDONLY);
    if (fd < 0)
        return data;
    char buffer[4096];
    for (;;) {
        const ssize_t got = ::read(fd, buffer, sizeof buffer);
        if (got <= 0)
            break;
        data.append(buffer, int(got));
    }
    ::close(fd);
#else
    Q_UNUSED(path)
#endif
    return data;
}

bool makeRawFile(const QByteArray &path, const QByteArray &content)
{
#if defined(Q_OS_UNIX)
    const int fd = ::open(path.constData(), O_WRONLY | O_CREAT | O_EXCL, 0644);
    if (fd < 0)
        return false;
    const bool written = ::write(fd, content.constData(), size_t(content.size()))
        == content.size();
    ::close(fd);
    return written;
#else
    Q_UNUSED(path)
    Q_UNUSED(content)
    return false;
#endif
}

// A server that holds one folder with one file and copies that file at a
// chosen pace, so a preview of a remote file can be timed and stopped without
// a real network. The entry is named after the source file. A full fetch
// copies it in `chunks` steps with a short sleep after each; a head fetch
// reads at most what it is asked for, in `headSteps` steps with `headDelayMs`
// after each. Both stop when cancelled and count the bytes they served, so a
// case can say how much of the remote file the preview really read.
class SlowRemoteBackend : public VfsBackend
{
public:
    SlowRemoteBackend(const QString &sourceFile, int chunks, int delayMs, int headSteps = 1,
                      int headDelayMs = 0)
        : m_source(sourceFile)
        , m_chunks(qMax(1, chunks))
        , m_delayMs(delayMs)
        , m_headSteps(qMax(1, headSteps))
        , m_headDelayMs(headDelayMs)
    {
        m_name = QFileInfo(sourceFile).fileName();
    }

    QString scheme() const override { return QStringLiteral("sftp"); }

    // Bytes of the source the backend has handed out, by full fetches and by
    // head reads together.
    qint64 bytesServed() const { return m_served.load(); }

    bool list(const VfsUri &uri, bool includeHidden, QVector<Entry> *entries,
              QString *error) override
    {
        Q_UNUSED(includeHidden)
        Q_UNUSED(error)
        entries->clear();
        if (uri.path == QLatin1String("/big")) {
            Entry entry;
            entry.name = m_name;
            entry.size = QFileInfo(m_source).size();
            entry.hasSize = true;
            entries->append(entry);
        }
        return true;
    }

    bool fetch(const VfsUri &uri, const QString &targetFile, QString *error) override
    {
        return fetchCancellable(uri, targetFile, error, {}, {});
    }

    bool fetchCancellable(const VfsUri &uri, const QString &targetFile, QString *error,
                          const std::function<void(qint64, qint64)> &progress,
                          const std::function<bool()> &cancelled)
    {
        Q_UNUSED(uri)
        QFile in(m_source);
        if (!in.open(QIODevice::ReadOnly)) {
            if (error)
                *error = QStringLiteral("Could not read the remote source");
            return false;
        }
        QFile out(targetFile);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            if (error)
                *error = QStringLiteral("Could not write the download");
            return false;
        }
        const qint64 total = in.size();
        const qint64 chunk = qMax<qint64>(1, (total + m_chunks - 1) / m_chunks);
        qint64 done = 0;
        while (done < total) {
            if (cancelled && cancelled()) {
                out.close();
                QFile::remove(targetFile);
                if (error)
                    *error = QStringLiteral("Cancelled");
                return false;
            }
            const QByteArray block = in.read(qMin(chunk, total - done));
            if (block.isEmpty())
                break;
            if (out.write(block) != block.size()) {
                out.close();
                QFile::remove(targetFile);
                if (error)
                    *error = QStringLiteral("Could not write the download");
                return false;
            }
            done += block.size();
            m_served.fetch_add(block.size());
            if (progress)
                progress(done, total);
            QThread::msleep(m_delayMs);
        }
        out.close();
        return true;
    }

    // Only the head, as a server that supports partial reads would send it.
    // No `override`: the case must also build against a tree without it.
    bool fetchHead(const VfsUri &uri, qint64 maxBytes, QByteArray *data, QString *error,
                   const std::function<void(qint64, qint64)> &progress,
                   const std::function<bool()> &cancelled)
    {
        Q_UNUSED(uri)
        QFile in(m_source);
        if (!in.open(QIODevice::ReadOnly)) {
            if (error)
                *error = QStringLiteral("Could not read the remote source");
            return false;
        }
        const qint64 total = qMin<qint64>(in.size(), maxBytes);
        const qint64 chunk = qMax<qint64>(1, (total + m_headSteps - 1) / m_headSteps);
        qint64 done = 0;
        while (done < total) {
            if (cancelled && cancelled()) {
                if (error)
                    *error = QStringLiteral("Cancelled");
                return false;
            }
            const QByteArray block = in.read(qMin(chunk, total - done));
            if (block.isEmpty())
                break;
            data->append(block);
            done += block.size();
            m_served.fetch_add(block.size());
            if (progress)
                progress(done, total);
            if (m_headDelayMs > 0)
                QThread::msleep(m_headDelayMs);
        }
        return true;
    }

private:
    QString m_source;
    QString m_name;
    int m_chunks = 1;
    int m_delayMs = 0;
    int m_headSteps = 1;
    int m_headDelayMs = 0;
    std::atomic<qint64> m_served{0};
};

// The first bytes of a real PNG file: enough for the MIME database to call
// the entry a picture, which is the kind a preview has to read whole. The
// rest of the member is filler, so decoding it for real fails and the pane
// falls back to naming its kind.
QByteArray pngSignature()
{
    return QByteArray("\x89PNG\r\n\x1a\n", 8) + QByteArray(46, '\0');
}

// Binary bytes that the MIME database does not call text, so a preview of the
// file is its name and kind and not its first lines. `head`, when given, is
// written first.
bool writeBinaryFile(const QString &path, int bytes, const QByteArray &head = QByteArray())
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    if (!head.isEmpty() && file.write(head) != head.size())
        return false;
    QByteArray block(64 * 1024, Qt::Uninitialized);
    for (int i = 0; i < block.size(); ++i)
        block[i] = char((i * 7 + 3) & 0xff);
    int left = bytes - int(head.size());
    while (left > 0) {
        const int chunk = qMin(left, int(block.size()));
        if (file.write(block.constData(), chunk) != chunk)
            return false;
        left -= chunk;
    }
    return true;
}

// Text bytes that the MIME database calls text: a first line the case can
// look for, then lines of filler up to `bytes`.
bool writeTextFile(const QString &path, qint64 bytes)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    const QByteArray first = QByteArrayLiteral("first line of the long notes file\n");
    QByteArray block = QByteArrayLiteral("and more text on this line of the notes file\n");
    while (block.size() < 64 * 1024)
        block += block;
    if (file.write(first) != first.size())
        return false;
    qint64 left = bytes - first.size();
    while (left > 0) {
        const int chunk = int(qMin<qint64>(left, block.size()));
        if (file.write(block.constData(), chunk) != chunk)
            return false;
        left -= chunk;
    }
    return true;
}

// Temporary files the preview leaves in the system's temp folder under this
// process's own name. A preview that finishes, fails or is stopped must leave
// none of them behind.
QStringList previewTempLeftovers()
{
    return QDir(QDir::tempPath())
        .entryList(QStringList{QStringLiteral("lister-preview-%1-*")
                                   .arg(QCoreApplication::applicationPid())},
                   QDir::Files | QDir::Hidden);
}

// A window that cannot answer a timer for a second is a window the user sees
// freeze. This asks for a tick every 10 ms and remembers the longest gap, which
// is the time the window thread could not paint or take a click.
class WindowHeartbeat
{
public:
    void start()
    {
        m_timer.setInterval(10);
        QObject::connect(&m_timer, &QTimer::timeout, [this]() {
            const qint64 now = m_clock.nsecsElapsed();
            if (m_last > 0) {
                const qint64 gap = (now - m_last) / 1000000;
                if (gap > m_worstMs) {
                    m_worstMs = gap;
                    m_worstAtMs = now / 1000000;
                }
            }
            m_last = now;
            ++m_ticks;
        });
        m_clock.start();
        m_timer.start();
    }
    void stop() { m_timer.stop(); }
    qint64 worstMs() const { return m_worstMs; }
    qint64 worstAtMs() const { return m_worstAtMs; }
    int ticks() const { return m_ticks; }

private:
    QTimer m_timer;
    QElapsedTimer m_clock;
    qint64 m_last = 0;
    qint64 m_worstMs = 0;
    qint64 m_worstAtMs = 0;
    int m_ticks = 0;
};

bool writeFileOfSize(const QString &path, int bytes)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    const QByteArray block(64 * 1024, 'x');
    int left = bytes;
    while (left > 0) {
        const int chunk = qMin(left, int(block.size()));
        if (file.write(block.constData(), chunk) != chunk)
            return false;
        left -= chunk;
    }
    return true;
}

// A .tar.bz2 holding one member of `bytes` bytes: `head` when given, then
// `filler` repeated up to the member's size. The fastest bzip2 level is used:
// the archive only has to be slow to read, and creating the fixture is not
// what the cases measure.
bool writeTarBz2WithHead(const QString &path, const QString &member, qint64 bytes,
                         const QByteArray &head, char filler)
{
    struct archive *writer = archive_write_new();
    if (!writer)
        return false;
    archive_write_set_format_pax_restricted(writer);
    archive_write_add_filter_bzip2(writer);
    archive_write_set_filter_option(writer, "bzip2", "compression-level", "1");
    bool ok = archive_write_open_filename(writer, QFile::encodeName(path).constData())
        == ARCHIVE_OK;
    struct archive_entry *entry = archive_entry_new();
    if (entry) {
        archive_entry_set_pathname(entry, member.toUtf8().constData());
        archive_entry_set_size(entry, bytes);
        archive_entry_set_filetype(entry, AE_IFREG);
        archive_entry_set_perm(entry, 0644);
        archive_entry_set_mtime(entry, 1700000000, 0);
        ok = ok && archive_write_header(writer, entry) == ARCHIVE_OK;
        archive_entry_free(entry);
    } else {
        ok = false;
    }
    qint64 written = 0;
    if (ok && !head.isEmpty()) {
        const QByteArray first = head.left(int(qMin<qint64>(head.size(), bytes)));
        ok = archive_write_data(writer, first.constData(), size_t(first.size())) == first.size();
        written = first.size();
    }
    const QByteArray block(1024 * 1024, filler);
    for (; ok && written < bytes;) {
        const int chunk = int(qMin<qint64>(bytes - written, block.size()));
        ok = archive_write_data(writer, block.constData(), size_t(chunk)) == chunk;
        written += chunk;
    }
    if (ok)
        ok = archive_write_close(writer) == ARCHIVE_OK;
    archive_write_free(writer);
    return ok;
}

// A .tar.bz2 holding one member of `bytes` zero bytes. Zeros compress to almost
// nothing on disk, but listing the archive still has to decompress the whole
// member to reach the end of the stream, which is what makes the listing slow.
bool writeZeroTarBz2(const QString &path, const QString &member, qint64 bytes)
{
    return writeTarBz2WithHead(path, member, bytes, QByteArray(), '\0');
}

// The same with the member's bytes read from a local file.
bool writeTarBz2FromFile(const QString &path, const QString &member, const QString &localFile)
{
    QFile in(localFile);
    if (!in.open(QIODevice::ReadOnly))
        return false;
    const qint64 bytes = in.size();
    struct archive *writer = archive_write_new();
    if (!writer)
        return false;
    archive_write_set_format_pax_restricted(writer);
    archive_write_add_filter_bzip2(writer);
    archive_write_set_filter_option(writer, "bzip2", "compression-level", "1");
    bool ok = archive_write_open_filename(writer, QFile::encodeName(path).constData())
        == ARCHIVE_OK;
    struct archive_entry *entry = archive_entry_new();
    if (entry) {
        archive_entry_set_pathname(entry, member.toUtf8().constData());
        archive_entry_set_size(entry, bytes);
        archive_entry_set_filetype(entry, AE_IFREG);
        archive_entry_set_perm(entry, 0644);
        archive_entry_set_mtime(entry, 1700000000, 0);
        ok = ok && archive_write_header(writer, entry) == ARCHIVE_OK;
        archive_entry_free(entry);
    } else {
        ok = false;
    }
    while (ok && !in.atEnd()) {
        const QByteArray block = in.read(1024 * 1024);
        if (block.isEmpty())
            break;
        ok = archive_write_data(writer, block.constData(), size_t(block.size()))
            == block.size();
    }
    if (ok)
        ok = archive_write_close(writer) == ARCHIVE_OK;
    archive_write_free(writer);
    return ok;
}

// The same in a .tar.gz. bzip2 squeezes text very slowly, and a text member
// only has to be slow to *read*; gzip does that at a fraction of the cost of
// building the fixture.
bool writeTarGzFromFile(const QString &path, const QString &member, const QString &localFile)
{
    QFile in(localFile);
    if (!in.open(QIODevice::ReadOnly))
        return false;
    const qint64 bytes = in.size();
    struct archive *writer = archive_write_new();
    if (!writer)
        return false;
    archive_write_set_format_pax_restricted(writer);
    archive_write_add_filter_gzip(writer);
    archive_write_set_filter_option(writer, "gzip", "compression-level", "1");
    bool ok = archive_write_open_filename(writer, QFile::encodeName(path).constData())
        == ARCHIVE_OK;
    struct archive_entry *entry = archive_entry_new();
    if (entry) {
        archive_entry_set_pathname(entry, member.toUtf8().constData());
        archive_entry_set_size(entry, bytes);
        archive_entry_set_filetype(entry, AE_IFREG);
        archive_entry_set_perm(entry, 0644);
        archive_entry_set_mtime(entry, 1700000000, 0);
        ok = ok && archive_write_header(writer, entry) == ARCHIVE_OK;
        archive_entry_free(entry);
    } else {
        ok = false;
    }
    while (ok && !in.atEnd()) {
        const QByteArray block = in.read(1024 * 1024);
        if (block.isEmpty())
            break;
        ok = archive_write_data(writer, block.constData(), size_t(block.size()))
            == block.size();
    }
    if (ok)
        ok = archive_write_close(writer) == ARCHIVE_OK;
    archive_write_free(writer);
    return ok;
}

// A JPEG big enough that its head is not the whole picture: noise compresses
// badly, so the file is a few hundred KiB and still decodes as a picture.
bool writeNoiseJpeg(const QString &path, int width, int height)
{
    QImage picture(width, height, QImage::Format_RGB32);
    if (picture.isNull())
        return false;
    quint32 seed = 0x1234567u;
    for (int y = 0; y < height; ++y) {
        auto *line = reinterpret_cast<QRgb *>(picture.scanLine(y));
        for (int x = 0; x < width; ++x) {
            seed = seed * 1664525u + 1013904223u;
            line[x] = qRgb(int(seed >> 16) & 0xff, int(seed >> 8) & 0xff, int(seed) & 0xff);
        }
    }
    return picture.save(path, "JPG", 85);
}

// Bytes under a folder, read from the listing only. Used to say whether a copy
// is finished without trusting that its folder simply exists yet.
qint64 folderBytes(const QString &folder)
{
    qint64 total = 0;
    QDirIterator it(folder, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        it.next();
        total += it.fileInfo().size();
    }
    return total;
}

// A message box the case does not expect would sit in its own event loop and
// hang the suite. This releases one and keeps its text, so the case can fail
// with what the box said.
struct UnexpectedBoxGuard
{
    QString text;
    QTimer timer;

    UnexpectedBoxGuard()
    {
        QObject::connect(&timer, &QTimer::timeout, [this]() {
            for (QWidget *widget : QApplication::topLevelWidgets()) {
                auto *box = qobject_cast<QMessageBox *>(widget);
                if (!box || !box->isVisible())
                    continue;
                if (text.isEmpty())
                    text = box->windowTitle() + QStringLiteral(": ") + box->text();
                box->accept();
            }
        });
        timer.start(50);
    }
};

// The progress window every long job of the app shows while it runs.
OperationDialog *operationDialogShown()
{
    for (QWidget *widget : QApplication::topLevelWidgets()) {
        if (auto *dialog = qobject_cast<OperationDialog *>(widget)) {
            if (dialog->isVisible())
                return dialog;
        }
    }
    return nullptr;
}

bool waitFor(const std::function<bool()> &condition, int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        if (condition())
            return true;
        QThread::msleep(5);
    }
    return condition();
}

} // namespace

// The preview under each panel, driven through the real window: selection
// moves, navigation, rename and delete go through the same paths the window
// uses, and one case grabs the window offscreen to prove the pane paints.
class TestPreviewWindow : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void init();
    void cleanup();
    void selectingAnotherEntryRefreshesThePane();
    void navigatingIntoAndBackRefreshesThePane();
    void renamingTheSelectedEntryRefreshesThePane();
    void deletingTheSelectedEntryLeavesNoStalePreview();
    void theToggleHidesThePaneAndSurvivesAReconstructedWindow();
    void thePanePaintsInTheWindowAndDoesNotEatTheListing();
    void largeFolderUnicodeNamesAndEmptyFolder();
    void aFolderDeletedWhilePreviewedStopsShowingItsContents();
    void undecodableNamesAreShownApartAndExplained();
    void copyingARawNameKeepsItsBytes();
    void trashingARawNameMovesItOutOfTheFolder();
    void rawNameRefusesChecksumsWithAReason();
    void rawNameRefusesBatchRenameAndProperties();
    void flatViewKeepsARawName();
    void undoOfACopiedRawNameRemovesTheCopy();
    void undoOfAMovedRawNamePutsTheBytesBack();
    void clipboardCopyAndPasteKeepARawName();
    void clipboardCopyAndPasteKeepAnOrdinaryName();
    void clipboardCutAndPasteMoveARawNameWithUndo();
    void renamingARawNameIsUndoneByItsBytes();
    void renamingAnOrdinaryNameIsUndoneToo();
    void emptyingTheTrashKeepsARawName();
    void emptyingTheTrashKeepsAnOrdinaryEntry();
    void emptyingTheTrashEmptiesVolumeTrash();
    void emptyingTheNativeTrashThroughTheCommand();
    void damagedRawPayloadPastesNothing();
    void pastingIntoTheSourceFolderLeavesItAlone();
    void rawConflictReplaceSwapsTheBytes();
    void rawConflictSkipKeepsTheDestination();
    void rawConflictKeepBothWritesTheExactName();
    void draggingARawNameIsRefused();
    void trashRestorePutsTheExactBytesBack();
    void trashingALargeTreeKeepsTheWindowAnswering();
    void cancellingALargeTrashLeavesNoEntryWithoutARecord();
    void emptyingDeletedFilesKeepsTheWindowAnswering();
    void duplicatingALargeFolderKeepsTheWindowAnswering();
    void cancellingADuplicateLeavesNoHalfCopy();
    void extractingALargeArchiveKeepsTheWindowAnswering();
    void cancellingALargeArchiveListingLeavesItUntouched();
    void previewingALargeArchiveMemberKeepsTheWindowAnswering();
    void cancellingAnArchiveMemberPreviewLeavesTheArchiveUntouched();
    void previewingASlowRemoteFileKeepsTheWindowAnswering();
    void cancellingASlowRemotePreviewLeavesNoTempFile();
    void pausingASlowRemotePreviewHoldsItAndResumes();
    void previewingAHugeImageKeepsTheWindowAnswering();
    void previewingALargeTextArchiveMemberReadsOnlyAHead();
    void previewingALargeBinaryArchiveMemberReadsOnlyAHead();
    void previewingALargeRemoteTextFileReadsOnlyAHead();
    void previewingALargeRemoteBinaryFileReadsOnlyAHead();
    void cancellingASlowRemoteHeadReadLeavesNoTempFile();
    void previewingAnImageInsideAnArchiveStillDecodesIt();
    void previewingARemoteImageStillDecodesIt();
    void previewingAn80MegapixelPngAndBmpDecodesThem();

private:
    QString sourcePath() const { return QDir(m_root.path()).filePath(QStringLiteral("source")); }
    QString destPath() const { return QDir(m_root.path()).filePath(QStringLiteral("dest")); }

    QTemporaryDir m_config;
    QTemporaryDir m_root;
    QString m_sourceUri;
    QString m_destUri;
};

void TestPreviewWindow::initTestCase()
{
    QVERIFY(m_config.isValid());
    QVERIFY(m_root.isValid());
    // The trash a raw name goes to must stay inside the test's own folder.
    qputenv("XDG_DATA_HOME", m_config.path().toUtf8());
    QCoreApplication::setOrganizationName(QStringLiteral("LististaTest"));
    QCoreApplication::setApplicationName(QStringLiteral("PreviewWindowTest"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_config.path());
    Vfs::instance().addBackend(std::make_shared<LocalBackend>());
    // The extract cases read an archive through the archive backend, which the
    // real program registers beside the local one.
    Vfs::instance().addBackend(std::make_shared<ArchiveBackend>());

    QVERIFY(QDir(m_root.path()).mkpath(QStringLiteral("source")));
    QVERIFY(QDir(m_root.path()).mkpath(QStringLiteral("dest")));
    m_sourceUri = QUrl::fromLocalFile(sourcePath()).toString();
    m_destUri = QUrl::fromLocalFile(destPath()).toString();
}

void TestPreviewWindow::init()
{
    QSettings settings;
    settings.clear();
    settings.setValue(QStringLiteral("startup/source"), m_sourceUri);
    settings.setValue(QStringLiteral("startup/dest"), m_destUri);
    settings.setValue(QStringLiteral("view/showHidden"), true);
    settings.setValue(QStringLiteral("ui/welcomeShown"), true);
    settings.sync();
}

void TestPreviewWindow::cleanup()
{
    QDir(QDir(m_config.path()).filePath(QStringLiteral("Trash"))).removeRecursively();
    // The bin lives under the same data home, so one case cannot list what an
    // earlier one left there.
    QDir(QDir(m_config.path()).filePath(QStringLiteral("listista"))).removeRecursively();
    for (const QString &root : {sourcePath(), destPath()}) {
        const QStringList names
            = QDir(root).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);
        for (const QString &name : names) {
            const QString path = QDir(root).filePath(name);
            if (QFileInfo(path).isDir() && !QFileInfo(path).isSymLink())
                QDir(path).removeRecursively();
            else
                QFile::remove(path);
        }

#if defined(Q_OS_UNIX)
        // Qt cannot name a file whose name is not valid UTF-8, so the folder
        // cleanup above walks past it; take those out by their bytes.
        const QByteArray rawRoot = QFile::encodeName(root);
        if (DIR *handle = ::opendir(rawRoot.constData())) {
            while (const dirent *item = ::readdir(handle)) {
                const QByteArray leaf(item->d_name);
                if (leaf == "." || leaf == ".." || !RawName::isLossy(leaf))
                    continue;
                ::unlink(RawName::path(rawRoot, leaf).constData());
            }
            ::closedir(handle);
        }
#endif
    }
}

void TestPreviewWindow::selectingAnotherEntryRefreshesThePane()
{
    QVERIFY(writeFile(QDir(sourcePath()).filePath(QStringLiteral("alpha.txt")),
                      QByteArray("content of alpha\n")));
    QVERIFY(writeFile(QDir(sourcePath()).filePath(QStringLiteral("beta.txt")),
                      QByteArray("content of beta\n")));

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 2, 5000);

    selectRow(panel, rowOf(panel, QStringLiteral("alpha.txt")));
    QTRY_VERIFY_WITH_TIMEOUT(previewText(panel).contains(QStringLiteral("content of alpha")), 5000);

    selectRow(panel, rowOf(panel, QStringLiteral("beta.txt")));
    QTRY_VERIFY_WITH_TIMEOUT(previewText(panel).contains(QStringLiteral("content of beta")), 5000);
    // The old entry's text must be gone, not merely joined by the new one.
    QVERIFY2(!previewText(panel).contains(QStringLiteral("content of alpha")),
             qPrintable(previewText(panel)));
    window.close();
}

void TestPreviewWindow::navigatingIntoAndBackRefreshesThePane()
{
    QVERIFY(QDir(sourcePath()).mkpath(QStringLiteral("inner")));
    QVERIFY(writeFile(QDir(sourcePath()).filePath(QStringLiteral("outer.txt")),
                      QByteArray("outer content\n")));
    QVERIFY(writeFile(QDir(sourcePath()).filePath(QStringLiteral("inner/deep.txt")),
                      QByteArray("deep content\n")));

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 2, 5000);

    selectRow(panel, rowOf(panel, QStringLiteral("inner")));
    QTRY_VERIFY_WITH_TIMEOUT(previewText(panel).contains(QStringLiteral("deep.txt")), 5000);

    // Open the folder the way the Return key does.
    runCommand(QStringLiteral("lister.open"));
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(Vfs::localPathOf(panel->uri())).fileName()
                                 == QStringLiteral("inner"),
                             5000);
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 5000);
    QTest::qWait(300);
    // The pane no longer describes the outer folder's "inner" entry.
    QVERIFY2(!previewText(panel).contains(QStringLiteral("deep.txt")),
             qPrintable(previewText(panel)));

    // Moving the cursor onto the only row gives that file's text.
    selectRow(panel, rowOf(panel, QStringLiteral("deep.txt")));
    QTRY_VERIFY_WITH_TIMEOUT(previewText(panel).contains(QStringLiteral("deep content")), 5000);

    // Back out: the pane must describe the outer folder again, not the inner one.
    runCommand(QStringLiteral("lister.historyBack"));
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 2, 5000);
    QTest::qWait(300);
    QVERIFY2(!previewText(panel).contains(QStringLiteral("deep content")),
             qPrintable(previewText(panel)));
    window.close();
}

void TestPreviewWindow::renamingTheSelectedEntryRefreshesThePane()
{
    // A file with an unknown type, so the pane shows its name as well as its
    // kind: that is what proves the pane followed the rename.
    QByteArray bytes;
    bytes.resize(256);
    for (int i = 0; i < bytes.size(); ++i)
        bytes[i] = char(i * 3 + 1);
    QVERIFY(writeFile(QDir(sourcePath()).filePath(QStringLiteral("before.bin")), bytes));

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 5000);
    selectRow(panel, rowOf(panel, QStringLiteral("before.bin")));
    QTRY_VERIFY_WITH_TIMEOUT(previewText(panel).contains(QStringLiteral("before.bin")), 5000);

    // The rename command asks for the new name in a modal box, so the test
    // performs the three calls that command makes after the answer: rename,
    // refresh the model, put the cursor on the new name.
    QString renamed;
    QString error;
    QVERIFY2(FileOps::rename(QDir(sourcePath()).filePath(QStringLiteral("before.bin")),
                             QStringLiteral("after.bin"), &renamed, &error),
             qPrintable(error));
    panel->model()->refresh();
    panel->selectName(QFileInfo(renamed).fileName());

    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 5000);
    QTest::qWait(300);
    QVERIFY2(previewText(panel).contains(QStringLiteral("after.bin")), qPrintable(previewText(panel)));
    QVERIFY2(!previewText(panel).contains(QStringLiteral("before.bin")),
             qPrintable(previewText(panel)));
    window.close();
}

void TestPreviewWindow::deletingTheSelectedEntryLeavesNoStalePreview()
{
    QVERIFY(writeFile(QDir(sourcePath()).filePath(QStringLiteral("doomed.txt")),
                      QByteArray("secret content\n")));
    QVERIFY(writeFile(QDir(sourcePath()).filePath(QStringLiteral("keeper.txt")),
                      QByteArray("kept content\n")));

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 2, 5000);
    selectRow(panel, rowOf(panel, QStringLiteral("doomed.txt")));
    QTRY_VERIFY_WITH_TIMEOUT(previewText(panel).contains(QStringLiteral("secret content")), 5000);

    // The entry disappears while its row is still on screen: the pane must
    // say so rather than keep showing the deleted file's text.
    QString error;
    QVERIFY2(FileOps::removePermanently({QDir(sourcePath()).filePath(QStringLiteral("doomed.txt"))},
                                        &error),
             qPrintable(error));
    selectRow(panel, rowOf(panel, QStringLiteral("keeper.txt")));
    selectRow(panel, rowOf(panel, QStringLiteral("doomed.txt")));
    QVERIFY2(!previewText(panel).contains(QStringLiteral("secret content")),
             qPrintable(previewText(panel)));
    QVERIFY2(previewText(panel).contains(QStringLiteral("gone")), qPrintable(previewText(panel)));

    // And the window survives the reload that follows a real delete.
    panel->model()->refresh();
    QTRY_VERIFY_WITH_TIMEOUT(panel->model()->rowCount() == 1
                                 || panel->model()->rowCount() == 2,
                             5000);
    QVERIFY2(!previewText(panel).contains(QStringLiteral("secret content")),
             qPrintable(previewText(panel)));
    window.close();
}

void TestPreviewWindow::theToggleHidesThePaneAndSurvivesAReconstructedWindow()
{
    QVERIFY(writeFile(QDir(sourcePath()).filePath(QStringLiteral("shown.txt")),
                      QByteArray("visible content\n")));

    {
        MainWindow window{QString()};
        Panel *panel = window.sourcePanel();
        QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 5000);
        QVERIFY(panel->previewVisible());
        QVERIFY(!previewOf(panel)->isHidden());

        runCommand(QStringLiteral("view.preview"));
        QVERIFY(!panel->previewVisible());
        QVERIFY(previewOf(panel)->isHidden());
        window.close();
    }

    // A new window reads the setting back, so the choice survives a restart.
    MainWindow rebuilt{QString()};
    Panel *panel = rebuilt.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 5000);
    QVERIFY2(!panel->previewVisible(), "the preview came back on after the window was rebuilt");
    QVERIFY(previewOf(panel)->isHidden());

    runCommand(QStringLiteral("view.preview"));
    QVERIFY(panel->previewVisible());
    QVERIFY(!previewOf(panel)->isHidden());
    rebuilt.close();
}

void TestPreviewWindow::thePanePaintsInTheWindowAndDoesNotEatTheListing()
{
    QVERIFY(writeFile(QDir(sourcePath()).filePath(QStringLiteral("paint.txt")),
                      QByteArray("PAINT ME PLEASE\n")));

    MainWindow window{QString()};
    window.resize(900, 600);
    window.show();
    QVERIFY(QTest::qWaitForWindowExposed(&window));
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 5000);
    selectRow(panel, rowOf(panel, QStringLiteral("paint.txt")));
    QTRY_VERIFY_WITH_TIMEOUT(previewText(panel).contains(QStringLiteral("PAINT ME")), 5000);

    QLabel *pane = previewOf(panel);
    QVERIFY(pane);
    QVERIFY2(pane->height() > 30 && pane->width() > 100,
             qPrintable(QStringLiteral("%1x%2").arg(pane->width()).arg(pane->height())));
    // The read bound and the layout cap keep it a strip, not a second listing.
    QVERIFY2(pane->height() <= 140, qPrintable(QString::number(pane->height())));
    QVERIFY2(pane->height() < panel->view()->height(),
             qPrintable(QStringLiteral("pane %1, listing %2")
                            .arg(pane->height())
                            .arg(panel->view()->height())));

    // Grab the window and look at the pane's pixels: the label's background and
    // at least some glyph pixels of a different colour.
    const QPixmap shot = window.grab();
    QVERIFY(!shot.isNull());
    const QImage image = shot.toImage();
    const QPoint corner = pane->mapTo(&window, QPoint(0, 0));
    QVERIFY(image.rect().contains(corner));
    const QRect region(corner, pane->size());
    const QRgb background = image.pixel(region.left() + 2, region.top() + 2);
    int painted = 0;
    for (int y = region.top(); y < region.bottom(); ++y) {
        for (int x = region.left(); x < region.right(); ++x) {
            if (image.pixel(x, y) != background)
                ++painted;
        }
    }
    QVERIFY2(painted > 50, qPrintable(QStringLiteral("only %1 painted pixels").arg(painted)));
    window.close();
}

void TestPreviewWindow::largeFolderUnicodeNamesAndEmptyFolder()
{
    // Unicode and spaces first, then a folder far larger than one screen.
    QVERIFY(writeFile(QDir(sourcePath()).filePath(QStringLiteral("a b.txt")),
                      QByteArray("space name\n")));
    QVERIFY(QDir(sourcePath()).mkpath(QStringLiteral("héllo 文件")));
    QVERIFY(QDir(sourcePath()).mkpath(QStringLiteral("empty")));
    QVERIFY(QDir(sourcePath()).mkpath(QStringLiteral("many")));
    const QString many = QDir(sourcePath()).filePath(QStringLiteral("many"));
    for (int i = 0; i < 20000; ++i) {
        if (!writeFile(QDir(many).filePath(QStringLiteral("%1.txt").arg(i, 5, 10, QLatin1Char('0'))),
                       QByteArray()))
            QFAIL("could not build the scratch folder");
    }

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_VERIFY_WITH_TIMEOUT(rowOf(panel, QStringLiteral("many")) >= 0, 15000);

    selectRow(panel, rowOf(panel, QStringLiteral("a b.txt")));
    QTRY_VERIFY_WITH_TIMEOUT(previewText(panel).contains(QStringLiteral("space name")), 5000);

    selectRow(panel, rowOf(panel, QStringLiteral("héllo 文件")));
    QTRY_VERIFY_WITH_TIMEOUT(previewText(panel).contains(QStringLiteral("héllo 文件")), 5000);

    selectRow(panel, rowOf(panel, QStringLiteral("empty")));
    QTRY_VERIFY_WITH_TIMEOUT(previewText(panel).contains(QStringLiteral("Empty folder")), 5000);

    QElapsedTimer clock;
    clock.start();
    selectRow(panel, rowOf(panel, QStringLiteral("many")));
    const QString text = previewText(panel);
    const qint64 elapsed = clock.elapsed();
    QVERIFY2(text.endsWith(QStringLiteral("\u2026")), qPrintable(text));
    QVERIFY2(text.split(QLatin1Char('\n')).size() <= 22, qPrintable(text));
    // Shared Windows CI has measured 252 ms for this 20,000-file preview
    // while Linux and macOS take much less. A bound of 1000 ms still catches
    // reading the whole folder (seconds) instead of the head and tail.
    QVERIFY2(elapsed < 1000, qPrintable(QStringLiteral("took %1 ms").arg(elapsed)));
    window.close();
}

// The previewed folder is removed by someone else while the row is on screen.
// The pane must stop describing it and the window must survive the reload.
void TestPreviewWindow::aFolderDeletedWhilePreviewedStopsShowingItsContents()
{
    QVERIFY(QDir(sourcePath()).mkpath(QStringLiteral("victim")));
    QVERIFY(writeFile(QDir(sourcePath()).filePath(QStringLiteral("victim/inside.txt")),
                      QByteArray("inside content\n")));
    QVERIFY(writeFile(QDir(sourcePath()).filePath(QStringLiteral("other.txt")),
                      QByteArray("other content\n")));

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 2, 5000);
    selectRow(panel, rowOf(panel, QStringLiteral("victim")));
    QTRY_VERIFY_WITH_TIMEOUT(previewText(panel).contains(QStringLiteral("inside.txt")), 5000);

    QVERIFY(QDir(QDir(sourcePath()).filePath(QStringLiteral("victim"))).removeRecursively());
    selectRow(panel, rowOf(panel, QStringLiteral("other.txt")));
    selectRow(panel, rowOf(panel, QStringLiteral("victim")));
    QVERIFY2(!previewText(panel).contains(QStringLiteral("inside.txt")),
             qPrintable(previewText(panel)));
    QVERIFY2(previewText(panel).contains(QStringLiteral("gone")), qPrintable(previewText(panel)));

    panel->model()->refresh();
    QTRY_VERIFY_WITH_TIMEOUT(panel->model()->rowCount() == 1, 5000);
    QVERIFY2(!previewText(panel).contains(QStringLiteral("inside.txt")),
             qPrintable(previewText(panel)));
    window.close();
}

// Two names that differ only in a byte no UTF-8 decoder accepts used to show
// as one text, and the pane described a file that could not be read. Both are
// now distinct rows, each with its own bytes and an honest preview.
void TestPreviewWindow::undecodableNamesAreShownApartAndExplained()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    const QByteArray first = QFile::encodeName(sourcePath()) + "/raw-\xff.txt";
    const QByteArray second = QFile::encodeName(sourcePath()) + "/raw-\xfe.txt";
    for (int i = 0; i < 2; ++i) {
        const int fd = ::open((i == 0 ? first : second).constData(),
                              O_WRONLY | O_CREAT | O_EXCL, 0644);
        if (fd < 0 && i == 0)
            QSKIP("this filesystem does not accept a name that is not valid UTF-8");
        QVERIFY(fd >= 0);
        QVERIFY(::write(fd, "hello", 5) == 5);
        ::close(fd);
    }

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 2, 5000);

    const int firstRow = rowOf(panel, QStringLiteral("raw-\\xFF.txt"));
    const int secondRow = rowOf(panel, QStringLiteral("raw-\\xFE.txt"));
    QVERIFY2(firstRow >= 0, "the 0xFF name is missing or was shown lossily");
    QVERIFY2(secondRow >= 0, "the 0xFE name is missing or was shown lossily");

    selectRow(panel, firstRow);
    QTRY_COMPARE_WITH_TIMEOUT(panel->currentEntry().rawName, QByteArrayLiteral("raw-\xff.txt"),
                              5000);
    QTRY_VERIFY_WITH_TIMEOUT(previewText(panel).contains(QStringLiteral("not valid UTF-8")),
                             5000);

    selectRow(panel, secondRow);
    QTRY_COMPARE_WITH_TIMEOUT(panel->currentEntry().rawName, QByteArrayLiteral("raw-\xfe.txt"),
                              5000);

    // Selecting the rows did not drop or merge either one.
    QCOMPARE(panel->model()->rowCount(), 2);
    window.close();
#endif
}

// Copy goes through the window's own command, and the destination must carry
// the same bytes and the same content as the source. The wait is on the bytes,
// not on the name: a raw transfer probes the destination name first (an empty
// file that is removed at once), so a wait on the name can catch the probe and
// read nothing. The verified copy is the only thing that ever holds the bytes.
void TestPreviewWindow::copyingARawNameKeepsItsBytes()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    const QByteArray name = QByteArrayLiteral("raw-copy-\xff.txt");
    const QByteArray source = RawName::path(QFile::encodeName(sourcePath()), name);
    if (!makeRawFile(source, QByteArrayLiteral("bytes through the window")))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 5000);
    selectRow(panel, rowOf(panel, QStringLiteral("raw-copy-\\xFF.txt")));

    runCommand(QStringLiteral("file.copy"));

    const QByteArray destination = RawName::path(QFile::encodeName(destPath()), name);
    QTRY_COMPARE_WITH_TIMEOUT(readRawBytes(destination),
                              QByteArrayLiteral("bytes through the window"), 10000);
    QVERIFY(RawName::isLossy(name));

    // The source is still there: a copy is not a move.
    QVERIFY(::access(source.constData(), F_OK) == 0);
    window.close();
#endif
}

void TestPreviewWindow::trashingARawNameMovesItOutOfTheFolder()
{
#if defined(Q_OS_MACOS) || !defined(Q_OS_UNIX)
    QSKIP("This case checks the freedesktop trash layout and bytes in names.");
#else
    const QByteArray source
        = RawName::path(QFile::encodeName(sourcePath()), QByteArrayLiteral("raw-trash-\xff.txt"));
    if (!makeRawFile(source, QByteArrayLiteral("throw me away")))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 5000);
    selectRow(panel, rowOf(panel, QStringLiteral("raw-trash-\\xFF.txt")));

    runCommand(QStringLiteral("file.trash"));

    QTRY_VERIFY_WITH_TIMEOUT(::access(source.constData(), F_OK) != 0, 5000);
    QVERIFY2(window.statusBar()->currentMessage().contains(QStringLiteral("trash")),
             qPrintable(window.statusBar()->currentMessage()));

    // It is in the trash, not deleted for good.
    const QDir files(QDir(m_config.path()).filePath(QStringLiteral("Trash/files")));
    const QStringList stored = files.entryList(QDir::Files | QDir::NoDotAndDotDot);
    QCOMPARE(stored.size(), 1);
    QCOMPARE(readRawBytes(QFile::encodeName(files.filePath(stored.first()))),
             QByteArrayLiteral("throw me away"));

    // Undo of that trash is a restore from the same record, so the name and
    // the content come back byte for byte.
    runCommand(QStringLiteral("edit.undo"));
    QTRY_VERIFY_WITH_TIMEOUT(::access(source.constData(), F_OK) == 0, 5000);
    QCOMPARE(readRawBytes(source), QByteArrayLiteral("throw me away"));
    window.close();
#endif
}

void TestPreviewWindow::rawNameRefusesChecksumsWithAReason()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    const QByteArray source = RawName::path(QFile::encodeName(sourcePath()),
                                           QByteArrayLiteral("raw-sum-\xff.txt"));
    if (!makeRawFile(source, QByteArrayLiteral("sum me")))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 5000);
    selectRow(panel, rowOf(panel, QStringLiteral("raw-sum-\\xFF.txt")));

    runCommand(QStringLiteral("file.checksums"));
    QCOMPARE(window.statusBar()->currentMessage(),
             QStringLiteral("raw-sum-\\xFF.txt has a name that is not valid UTF-8; checksums is "
                            "not supported for it."));
    window.close();
#endif
}

// The two commands that reach their guard before any dialog opens, so the
// exact sentence can be read off the status line.
void TestPreviewWindow::rawNameRefusesBatchRenameAndProperties()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    const QByteArray source = RawName::path(QFile::encodeName(sourcePath()),
                                           QByteArrayLiteral("raw-command-\xff.txt"));
    if (!makeRawFile(source, QByteArrayLiteral("commands")))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 5000);
    selectRow(panel, rowOf(panel, QStringLiteral("raw-command-\\xFF.txt")));

    runCommand(QStringLiteral("file.renameBatch"));
    QCOMPARE(window.statusBar()->currentMessage(),
             QStringLiteral("raw-command-\\xFF.txt has a name that is not valid UTF-8; batch "
                            "rename is not supported for it."));

    runCommand(QStringLiteral("file.properties"));
    QCOMPARE(window.statusBar()->currentMessage(),
             QStringLiteral("raw-command-\\xFF.txt has a name that is not valid UTF-8; "
                            "properties is not supported for it."));
    window.close();
#endif
}

// Flat View walks with raw reads now, so it keeps a name that is not valid
// UTF-8 and says that it is showing the tree.
void TestPreviewWindow::flatViewKeepsARawName()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    const QByteArray source = RawName::path(QFile::encodeName(sourcePath()),
                                           QByteArrayLiteral("raw-flat-\xff.txt"));
    if (!makeRawFile(source, QByteArrayLiteral("flat")))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 5000);

    runCommand(QStringLiteral("view.flat"));
    QCOMPARE(window.statusBar()->currentMessage(),
             QStringLiteral("Flat View: showing the whole local tree."));
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 5000);
    const Entry entry = panel->model()->entriesForRows({0}).value(0);
    QCOMPARE(entry.name, QStringLiteral("raw-flat-\\xFF.txt"));
    QCOMPARE(entry.rawName, QByteArrayLiteral("raw-flat-\xff.txt"));
    window.close();
#endif
}

// Undo of a copy made by the window removes exactly the copy it created, by
// the bytes it recorded, and leaves the source alone.
void TestPreviewWindow::undoOfACopiedRawNameRemovesTheCopy()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    const QByteArray name = QByteArrayLiteral("raw-undo-copy-\xff.txt");
    const QByteArray source = RawName::path(QFile::encodeName(sourcePath()), name);
    if (!makeRawFile(source, QByteArrayLiteral("copy, then undo")))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 5000);
    selectRow(panel, rowOf(panel, QStringLiteral("raw-undo-copy-\\xFF.txt")));

    runCommand(QStringLiteral("file.copy"));
    const QByteArray destination = RawName::path(QFile::encodeName(destPath()), name);
    // Wait for the verified bytes, not for the name: the name probe is empty.
    QTRY_COMPARE_WITH_TIMEOUT(readRawBytes(destination), QByteArrayLiteral("copy, then undo"),
                              10000);
    // The journal entry is pushed when the job reports, so wait for the
    // window's own end-of-job line before undoing.
    QTRY_VERIFY_WITH_TIMEOUT(window.statusBar()->currentMessage().contains(QStringLiteral("Done")),
                             5000);

    runCommand(QStringLiteral("edit.undo"));
    QTRY_VERIFY_WITH_TIMEOUT(::access(destination.constData(), F_OK) != 0, 5000);
    QVERIFY(::access(source.constData(), F_OK) == 0);
    QCOMPARE(readRawBytes(source), QByteArrayLiteral("copy, then undo"));
    window.close();
#endif
}

// Undo of a move puts the entry back under its original bytes, with the same
// content, and the destination is gone.
void TestPreviewWindow::undoOfAMovedRawNamePutsTheBytesBack()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    const QByteArray name = QByteArrayLiteral("raw-undo-move-\xff.txt");
    const QByteArray source = RawName::path(QFile::encodeName(sourcePath()), name);
    if (!makeRawFile(source, QByteArrayLiteral("move, then undo")))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 5000);
    selectRow(panel, rowOf(panel, QStringLiteral("raw-undo-move-\\xFF.txt")));

    runCommand(QStringLiteral("file.move"));
    const QByteArray destination = RawName::path(QFile::encodeName(destPath()), name);
    QTRY_COMPARE_WITH_TIMEOUT(readRawBytes(destination), QByteArrayLiteral("move, then undo"),
                              10000);
    QTRY_VERIFY_WITH_TIMEOUT(::access(source.constData(), F_OK) != 0, 5000);
    QTRY_VERIFY_WITH_TIMEOUT(window.statusBar()->currentMessage().contains(QStringLiteral("Done")),
                             5000);

    runCommand(QStringLiteral("edit.undo"));
    QTRY_VERIFY_WITH_TIMEOUT(::access(source.constData(), F_OK) == 0, 5000);
    QVERIFY(::access(destination.constData(), F_OK) != 0);
    QCOMPARE(readRawBytes(source), QByteArrayLiteral("move, then undo"));
    window.close();
#endif
}

// Copy and paste carry a name no URL can: the clipboard holds a byte payload,
// and the paste runs the same RawName copy the copy command uses, so the name
// and the content arrive exactly.
void TestPreviewWindow::clipboardCopyAndPasteKeepARawName()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    const QByteArray name = QByteArrayLiteral("raw-paste-\xff.txt");
    const QByteArray source = RawName::path(QFile::encodeName(sourcePath()), name);
    if (!makeRawFile(source, QByteArrayLiteral("clipboard bytes")))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");

    MainWindow window{QString()};
    Panel *source_panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(source_panel->model()->rowCount(), 1, 5000);
    selectRow(source_panel, rowOf(source_panel, QStringLiteral("raw-paste-\\xFF.txt")));

    runCommand(QStringLiteral("file.clipboardCopy"));
    QVERIFY2(!window.statusBar()->currentMessage().contains(QStringLiteral("not valid UTF-8")),
             qPrintable(window.statusBar()->currentMessage()));

    const QMimeData *mime = QApplication::clipboard()->mimeData();
    QVERIFY(mime);
    QVERIFY(mime->hasFormat(QStringLiteral("application/x-listista-raw-names")));
    QVERIFY2(mime->data(QStringLiteral("application/x-listista-raw-names")).contains("%FF"),
             "the payload did not keep the name bytes");

    window.setActivePanel(window.destPanel());
    runCommand(QStringLiteral("file.clipboardPaste"));

    const QByteArray destination = RawName::path(QFile::encodeName(destPath()), name);
    QTRY_COMPARE_WITH_TIMEOUT(readRawBytes(destination), QByteArrayLiteral("clipboard bytes"),
                              10000);
    QVERIFY2(!window.statusBar()->currentMessage().contains(QStringLiteral("not valid UTF-8")),
             qPrintable(window.statusBar()->currentMessage()));

    // A copy left the source where it was.
    QVERIFY(::access(source.constData(), F_OK) == 0);
    window.close();
#endif
}

// The ordinary case still goes through the URL path, unchanged.
void TestPreviewWindow::clipboardCopyAndPasteKeepAnOrdinaryName()
{
    QVERIFY(writeFile(QDir(sourcePath()).filePath(QStringLiteral("plain-clip.txt")),
                      QByteArrayLiteral("plain clipboard bytes")));

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 5000);
    selectRow(panel, rowOf(panel, QStringLiteral("plain-clip.txt")));

    runCommand(QStringLiteral("file.clipboardCopy"));
    const QMimeData *mime = QApplication::clipboard()->mimeData();
    QVERIFY(mime);
    QVERIFY(mime->hasUrls());

    window.setActivePanel(window.destPanel());
    runCommand(QStringLiteral("file.clipboardPaste"));

    const QString destination = QDir(destPath()).filePath(QStringLiteral("plain-clip.txt"));
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(destination), 10000);
    QFile copied(destination);
    QVERIFY(copied.open(QIODevice::ReadOnly));
    QCOMPARE(copied.readAll(), QByteArrayLiteral("plain clipboard bytes"));
    copied.close();
    window.close();
}

// The rename command turns a raw name into an ordinary one. Its journal entry
// keeps the old name as bytes, so Undo restores the exact name, not the text
// with replacement characters.
void TestPreviewWindow::renamingARawNameIsUndoneByItsBytes()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    const QByteArray source = RawName::path(QFile::encodeName(sourcePath()),
                                           QByteArrayLiteral("raw-rename-\xff.txt"));
    if (!makeRawFile(source, QByteArrayLiteral("rename and undo")))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 5000);
    selectRow(panel, rowOf(panel, QStringLiteral("raw-rename-\\xFF.txt")));

    const QString renamed = QDir(sourcePath()).filePath(QStringLiteral("renamed-plain.txt"));
    answerNextRename(QStringLiteral("renamed-plain.txt"));
    runCommand(QStringLiteral("file.rename"));

    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(renamed), 5000);
    QVERIFY(::access(source.constData(), F_OK) != 0);
    // The command no longer says the old name is lost.
    QVERIFY2(!window.statusBar()->currentMessage().contains(QStringLiteral("could not be restored")),
             qPrintable(window.statusBar()->currentMessage()));

    runCommand(QStringLiteral("edit.undo"));
    QTRY_VERIFY_WITH_TIMEOUT(::access(source.constData(), F_OK) == 0, 10000);
    QVERIFY(!QFile::exists(renamed));
    QCOMPARE(readRawBytes(source), QByteArrayLiteral("rename and undo"));
    window.close();
#endif
}

// The ordinary rename is unchanged: the same command, answered the same way,
// still renames and still undoes to the same text path.
void TestPreviewWindow::renamingAnOrdinaryNameIsUndoneToo()
{
    const QString source = QDir(sourcePath()).filePath(QStringLiteral("plain-rename.txt"));
    QVERIFY(writeFile(source, QByteArrayLiteral("plain rename")));

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 5000);
    selectRow(panel, rowOf(panel, QStringLiteral("plain-rename.txt")));

    const QString renamed = QDir(sourcePath()).filePath(QStringLiteral("plain-renamed.txt"));
    answerNextRename(QStringLiteral("plain-renamed.txt"));
    runCommand(QStringLiteral("file.rename"));
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(renamed), 5000);

    runCommand(QStringLiteral("edit.undo"));
    QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(source), 10000);
    QVERIFY(!QFile::exists(renamed));
    QFile restored(source);
    QVERIFY(restored.open(QIODevice::ReadOnly));
    QCOMPARE(restored.readAll(), QByteArrayLiteral("plain rename"));
    window.close();
}

// Emptying the trash hands each entry to the recovery bin. A raw name is in the
// entry's .trashinfo record as bytes, so the bin entry carries it; Undo puts the
// exact name and content back where the file came from.
void TestPreviewWindow::emptyingTheTrashKeepsARawName()
{
#if defined(Q_OS_MACOS) || !defined(Q_OS_UNIX)
    QSKIP("This case checks the freedesktop trash layout and bytes in names.");
#else
    const QByteArray name = QByteArrayLiteral("raw-empty-\xff.txt");
    const QByteArray source = RawName::path(QFile::encodeName(sourcePath()), name);
    if (!makeRawFile(source, QByteArrayLiteral("out of the trash")))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 5000);
    selectRow(panel, rowOf(panel, QStringLiteral("raw-empty-\\xFF.txt")));

    runCommand(QStringLiteral("file.trash"));
    QTRY_VERIFY_WITH_TIMEOUT(::access(source.constData(), F_OK) != 0, 5000);

    const QDir trashFiles(QDir(m_config.path()).filePath(QStringLiteral("Trash/files")));
    QCOMPARE(trashFiles.entryList(QDir::Files | QDir::NoDotAndDotDot).size(), 1);

    answerNextQuestion();
    runCommand(QStringLiteral("file.emptyTrash"));
    QTRY_VERIFY_WITH_TIMEOUT(window.statusBar()->currentMessage().contains(QStringLiteral("Done")),
                             10000);

    // The real bin entry, from the record the trash wrote, keeps the bytes.
    QTRY_COMPARE_WITH_TIMEOUT(RecoveryBin::list().size(), 1, 5000);
    const RecoveryBin::StoredEntry entry = RecoveryBin::list().first();
    QVERIFY(entry.restorable);
    QCOMPARE(entry.item.rawName, name);
    QCOMPARE(entry.name, RawName::display(name));
    QCOMPARE(trashFiles.entryList(QDir::Files | QDir::NoDotAndDotDot).size(), 0);

    runCommand(QStringLiteral("edit.undo"));
    QTRY_VERIFY_WITH_TIMEOUT(::access(source.constData(), F_OK) == 0, 10000);
    QCOMPARE(readRawBytes(source), QByteArrayLiteral("out of the trash"));
    // The record goes just after the entry moves, on the worker, so wait for it.
    QTRY_VERIFY_WITH_TIMEOUT(RecoveryBin::list().isEmpty(), 5000);
    window.close();
#endif
}

// The ordinary entry is emptied and undone exactly as it was: the record's
// stored name is the one the bin holds, and Undo puts it back in the trash.
void TestPreviewWindow::emptyingTheTrashKeepsAnOrdinaryEntry()
{
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    QSKIP("This case drives the freedesktop home trash and empty-trash command.");
#endif
    const QString source = QDir(sourcePath()).filePath(QStringLiteral("plain-empty.txt"));
    QVERIFY(writeFile(source, QByteArrayLiteral("plain trash")));

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 5000);
    selectRow(panel, rowOf(panel, QStringLiteral("plain-empty.txt")));

    runCommand(QStringLiteral("file.trash"));
    QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(source), 5000);

    answerNextQuestion();
    runCommand(QStringLiteral("file.emptyTrash"));
    QTRY_VERIFY_WITH_TIMEOUT(RecoveryBin::list().size() == 1, 10000);
    const RecoveryBin::StoredEntry entry = RecoveryBin::list().first();
    QVERIFY(entry.restorable);
    QVERIFY(entry.item.rawName.isEmpty());

    QTRY_VERIFY_WITH_TIMEOUT(window.statusBar()->currentMessage().contains(QStringLiteral("Done")),
                             10000);
    runCommand(QStringLiteral("edit.undo"));

    const QDir trashFiles(QDir(m_config.path()).filePath(QStringLiteral("Trash/files")));
    QTRY_COMPARE_WITH_TIMEOUT(trashFiles.entryList(QDir::Files | QDir::NoDotAndDotDot).size(), 1,
                              10000);
    QVERIFY(!QFile::exists(source));
    QTRY_VERIFY_WITH_TIMEOUT(RecoveryBin::list().isEmpty(), 5000);
    window.close();
}

// Emptying the trash has to visit the per-volume trash folder as well as the
// home trash. A raw name there is recorded relative to the volume root, so the
// recovery bin must get the resolved folder or Undo cannot put it back.
void TestPreviewWindow::emptyingTheTrashEmptiesVolumeTrash()
{
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN) || !defined(Q_OS_UNIX)
    QSKIP("This case checks the freedesktop per-volume trash.");
#else
    QTemporaryDir other(QStringLiteral("/dev/shm/listista-emptyvolume-XXXXXX"));
    if (!other.isValid())
        QSKIP("this machine has no second filesystem for a per-volume trash");
    struct stat here = {};
    struct stat there = {};
    if (::stat(QFile::encodeName(m_config.path()).constData(), &here) != 0
        || ::stat(QFile::encodeName(other.path()).constData(), &there) != 0
        || here.st_dev == there.st_dev) {
        QSKIP("the second folder is on the same filesystem as the home trash");
    }

    const QByteArray name = QByteArrayLiteral("raw-volume-empty-\xff.txt");
    const QByteArray source = RawName::path(QFile::encodeName(other.path()), name);
    if (!makeRawFile(source, QByteArrayLiteral("from the volume trash")))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");

    QSettings settings;
    settings.setValue(QStringLiteral("startup/source"),
                      QUrl::fromLocalFile(other.path()).toString());
    settings.sync();

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 5000);
    selectRow(panel, rowOf(panel, QStringLiteral("raw-volume-empty-\\xFF.txt")));

    runCommand(QStringLiteral("file.trash"));
    QTRY_VERIFY_WITH_TIMEOUT(::access(source.constData(), F_OK) != 0, 5000);

    QString volumeBase;
    for (const QString &base : FileOps::trashBases()) {
        const QDir files(base + QStringLiteral("/files"));
        if (files.exists()
            && !files.entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden
                                | QDir::System)
                    .isEmpty()) {
            volumeBase = base;
            break;
        }
    }
    QVERIFY2(!volumeBase.isEmpty(), "the file must go to the volume trash");
    TestPlatform::VolumeTrashCleanup cleanup;
    cleanup.add(volumeBase);
    const QDir volumeFiles(volumeBase + QStringLiteral("/files"));
    QCOMPARE(volumeFiles.entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden
                                   | QDir::System)
                 .size(),
             1);
    const QDir homeFiles(QDir(m_config.path()).filePath(QStringLiteral("Trash/files")));
    QVERIFY(homeFiles.entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden
                                | QDir::System)
                .isEmpty());

    answerNextQuestion();
    runCommand(QStringLiteral("file.emptyTrash"));
    // Wait for the sidecar to be written too: the stored file appears in the
    // bin just before its record does.
    QTRY_VERIFY_WITH_TIMEOUT(!RecoveryBin::list().isEmpty()
                                 && RecoveryBin::list().first().restorable,
                             10000);
    QCOMPARE(RecoveryBin::list().size(), 1);
    const RecoveryBin::StoredEntry entry = RecoveryBin::list().first();
    QVERIFY(entry.restorable);
    QCOMPARE(entry.item.rawName, name);
    QCOMPARE(entry.name, RawName::display(name));
    QTRY_VERIFY_WITH_TIMEOUT(window.statusBar()->currentMessage().contains(QStringLiteral("Done")),
                             10000);
    QTRY_COMPARE_WITH_TIMEOUT(volumeFiles.entryList(QDir::AllEntries | QDir::NoDotAndDotDot
                                                    | QDir::Hidden | QDir::System)
                                  .size(),
                              0, 5000);
    const QDir volumeInfo(volumeBase + QStringLiteral("/info"));
    QCOMPARE(volumeInfo.entryList(QDir::Files | QDir::Hidden).size(), 0);

    runCommand(QStringLiteral("edit.undo"));
    QTRY_VERIFY_WITH_TIMEOUT(::access(source.constData(), F_OK) == 0, 10000);
    QCOMPARE(readRawBytes(source), QByteArrayLiteral("from the volume trash"));
    QTRY_VERIFY_WITH_TIMEOUT(RecoveryBin::list().isEmpty(), 5000);
    ::unlink(source.constData());
    QDir(other.path()).removeRecursively();
    window.close();
#endif
}

// Empty trash on the native platforms visits every real trash base and removes
// each entry's record, and Undo brings the entry back into the trash until the
// recovery bin is emptied.
void TestPreviewWindow::emptyingTheNativeTrashThroughTheCommand()
{
#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
    QSKIP("This case drives the native Windows and macOS trash.");
#else
    const QString source = QDir(sourcePath()).filePath(QStringLiteral("native-empty.txt"));
    QVERIFY(writeFile(source, QByteArrayLiteral("native trash")));

    const auto allTrashPaths = []() {
        QStringList paths;
        for (const QString &base : FileOps::trashBases()) {
            for (const QString &name : FileOps::trashEntryNames(base))
                paths.append(FileOps::trashEntryPath(base, name));
        }
        return paths;
    };
    const QStringList before = allTrashPaths();

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 5000);
    selectRow(panel, rowOf(panel, QStringLiteral("native-empty.txt")));

    runCommand(QStringLiteral("file.trash"));
    QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(source), 10000);
    QStringList added;
    for (const QString &path : allTrashPaths()) {
        if (!before.contains(path))
            added.append(path);
    }
    QCOMPARE(added.size(), 1);
    const QString stored = added.first();

    answerNextQuestion();
    runCommand(QStringLiteral("file.emptyTrash"));
    QTRY_VERIFY_WITH_TIMEOUT(!RecoveryBin::list().isEmpty(), 15000);
    // The undo entry goes in when the task finishes; waiting only for the bin
    // record can race ahead of that on a slower runner.
    QTRY_VERIFY_WITH_TIMEOUT(window.statusBar()->currentMessage().contains(QStringLiteral("Done")),
                             15000);
    // A runner's trash can already hold its own entries, so find this test's
    // item in the bin instead of expecting the bin to hold only one item.
    bool storedInBin = false;
    const QString cleanStored = QDir::cleanPath(stored);
    for (const RecoveryBin::StoredEntry &entry : RecoveryBin::list()) {
        if (QDir::cleanPath(entry.item.originalPath) == cleanStored) {
            QVERIFY2(entry.restorable, qPrintable(entry.problem));
            storedInBin = true;
            break;
        }
    }
    QVERIFY2(storedInBin, qPrintable(stored));
    QVERIFY2(!QFileInfo::exists(stored), qPrintable(stored));

    runCommand(QStringLiteral("edit.undo"));
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(stored), 10000);
    QFile back(stored);
    QVERIFY(back.open(QIODevice::ReadOnly));
    QCOMPARE(back.readAll(), QByteArrayLiteral("native trash"));
    // Windows cannot delete a file that is still open.
    back.close();
    QTRY_VERIFY_WITH_TIMEOUT(RecoveryBin::list().isEmpty(), 10000);

    // Remove only this test's entry. Any entry the runner already had in its
    // trash was restored by Undo and must stay there.
    QVERIFY2(QFile::remove(stored), qPrintable(stored));
    window.close();
#endif
}

// A cut paste is a move: the bytes go to the destination, leave the source,
// and Undo brings them back to the source under the same name.
void TestPreviewWindow::clipboardCutAndPasteMoveARawNameWithUndo()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    const QByteArray name = QByteArrayLiteral("raw-cut-\xff.txt");
    const QByteArray source = RawName::path(QFile::encodeName(sourcePath()), name);
    if (!makeRawFile(source, QByteArrayLiteral("cut and paste")))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 5000);
    selectRow(panel, rowOf(panel, QStringLiteral("raw-cut-\\xFF.txt")));

    runCommand(QStringLiteral("file.clipboardCut"));
    QCOMPARE(window.statusBar()->currentMessage(), QStringLiteral("Cut to clipboard."));

    window.setActivePanel(window.destPanel());
    runCommand(QStringLiteral("file.clipboardPaste"));

    const QByteArray destination = RawName::path(QFile::encodeName(destPath()), name);
    QTRY_COMPARE_WITH_TIMEOUT(readRawBytes(destination), QByteArrayLiteral("cut and paste"),
                              10000);
    QTRY_VERIFY_WITH_TIMEOUT(::access(source.constData(), F_OK) != 0, 10000);
    QTRY_VERIFY_WITH_TIMEOUT(window.statusBar()->currentMessage().contains(QStringLiteral("Done")),
                             5000);

    runCommand(QStringLiteral("edit.undo"));
    QTRY_VERIFY_WITH_TIMEOUT(::access(source.constData(), F_OK) == 0, 10000);
    QVERIFY(::access(destination.constData(), F_OK) != 0);
    QCOMPARE(readRawBytes(source), QByteArrayLiteral("cut and paste"));
    window.close();
#endif
}

// A payload that is truncated, or that names something other than one leaf,
// is refused before a task starts: nothing is created, probed or replaced, and
// nothing crashes.
void TestPreviewWindow::damagedRawPayloadPastesNothing()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    MainWindow window{QString()};
    Panel *panel = window.destPanel();
    window.setActivePanel(panel);
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 0, 5000);

    const QString damaged = QStringLiteral("The clipboard data is damaged; nothing was pasted.");
    const QString format = QStringLiteral("application/x-listista-raw-names");
    const QList<QByteArray> payloads = {
        QByteArrayLiteral("%2Ftmp\n"),            // a folder and no names
        QByteArrayLiteral("%2Ftmp\nbad%00name\n"), // a name with a NUL inside
        QByteArrayLiteral("%2Ftmp\n..%2Fescape\n"), // a name that leaves the folder
    };
    for (const QByteArray &payload : payloads) {
        auto *mime = new QMimeData;
        mime->setData(format, payload);
        QApplication::clipboard()->setMimeData(mime);

        runCommand(QStringLiteral("file.clipboardPaste"));
        QCOMPARE(window.statusBar()->currentMessage(), damaged);
        QCOMPARE(panel->model()->rowCount(), 0);
    }

    // Neither the cut-off name nor the escaping one reached the disk.
    QVERIFY(QDir(destPath()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot).isEmpty());
    QVERIFY(!QFile::exists(QDir(m_root.path()).filePath(QStringLiteral("escape"))));
    window.close();
#endif
}

// Copy then paste inside the same folder is a no-op that says so, and the
// source keeps its bytes and the only row.
void TestPreviewWindow::pastingIntoTheSourceFolderLeavesItAlone()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    const QByteArray source = RawName::path(QFile::encodeName(sourcePath()),
                                           QByteArrayLiteral("raw-same-\xff.txt"));
    if (!makeRawFile(source, QByteArrayLiteral("stay here")))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 5000);
    selectRow(panel, rowOf(panel, QStringLiteral("raw-same-\\xFF.txt")));

    runCommand(QStringLiteral("file.clipboardCopy"));
    runCommand(QStringLiteral("file.clipboardPaste"));

    QCOMPARE(window.statusBar()->currentMessage(),
             QStringLiteral("The items are already in this folder."));
    QCOMPARE(readRawBytes(source), QByteArrayLiteral("stay here"));
    QCOMPARE(panel->model()->rowCount(), 1);

    // The same guard covers a cut, so the entry is not moved onto itself.
    runCommand(QStringLiteral("file.clipboardCut"));
    runCommand(QStringLiteral("file.clipboardPaste"));
    QCOMPARE(window.statusBar()->currentMessage(),
             QStringLiteral("The items are already in this folder."));
    QCOMPARE(readRawBytes(source), QByteArrayLiteral("stay here"));
    QCOMPARE(panel->model()->rowCount(), 1);
    window.close();
#endif
}

// A raw-name copy that meets its own name at the destination asks the same
// question an ordinary copy asks. Replace swaps the bytes and leaves the source.
void TestPreviewWindow::rawConflictReplaceSwapsTheBytes()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    const QByteArray name = QByteArrayLiteral("raw-conflict-\xff.txt");
    const QByteArray source = RawName::path(QFile::encodeName(sourcePath()), name);
    const QByteArray destination = RawName::path(QFile::encodeName(destPath()), name);
    if (!makeRawFile(source, QByteArrayLiteral("new bytes")))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    QVERIFY(makeRawFile(destination, QByteArrayLiteral("old bytes")));

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 5000);
    selectRow(panel, rowOf(panel, QStringLiteral("raw-conflict-\\xFF.txt")));

    answerNextConflict(QStringLiteral("Replace"));
    runCommand(QStringLiteral("file.copy"));

    QTRY_COMPARE_WITH_TIMEOUT(readRawBytes(destination), QByteArrayLiteral("new bytes"), 10000);
    QCOMPARE(readRawBytes(source), QByteArrayLiteral("new bytes"));
    // Replace does not also keep the old name as a second entry.
    QCOMPARE(rawNamesIn(destPath()).size(), 1);
    window.close();
#endif
}

// Skip leaves both sides exactly as they were, says so, and is not a failure.
void TestPreviewWindow::rawConflictSkipKeepsTheDestination()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    const QByteArray name = QByteArrayLiteral("raw-skip-\xff.txt");
    const QByteArray source = RawName::path(QFile::encodeName(sourcePath()), name);
    const QByteArray destination = RawName::path(QFile::encodeName(destPath()), name);
    if (!makeRawFile(source, QByteArrayLiteral("new bytes")))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    QVERIFY(makeRawFile(destination, QByteArrayLiteral("old bytes")));

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 5000);
    selectRow(panel, rowOf(panel, QStringLiteral("raw-skip-\\xFF.txt")));

    answerNextConflict(QStringLiteral("Skip"));
    runCommand(QStringLiteral("file.copy"));

    QTRY_VERIFY_WITH_TIMEOUT(
        window.statusBar()->currentMessage().contains(QStringLiteral("1 skipped")), 10000);
    QCOMPARE(readRawBytes(destination), QByteArrayLiteral("old bytes"));
    QCOMPARE(readRawBytes(source), QByteArrayLiteral("new bytes"));
    QCOMPARE(rawNamesIn(destPath()).size(), 1);
    window.close();
#endif
}

// Keep both writes the ordinary " (2)" spelling with the source's bytes, so the
// name that lands on disk is the exact byte string, and Undo removes only it.
void TestPreviewWindow::rawConflictKeepBothWritesTheExactName()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    const QByteArray name = QByteArrayLiteral("raw-keep-\xff.txt");
    const QByteArray keptName = QByteArrayLiteral("raw-keep-\xff (2).txt");
    const QByteArray source = RawName::path(QFile::encodeName(sourcePath()), name);
    const QByteArray destination = RawName::path(QFile::encodeName(destPath()), name);
    const QByteArray kept = RawName::path(QFile::encodeName(destPath()), keptName);
    if (!makeRawFile(source, QByteArrayLiteral("new bytes")))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    QVERIFY(makeRawFile(destination, QByteArrayLiteral("old bytes")));

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 5000);
    selectRow(panel, rowOf(panel, QStringLiteral("raw-keep-\\xFF.txt")));

    answerNextConflict(QStringLiteral("Keep both"));
    runCommand(QStringLiteral("file.copy"));

    QTRY_COMPARE_WITH_TIMEOUT(readRawBytes(kept), QByteArrayLiteral("new bytes"), 10000);
    QCOMPARE(readRawBytes(destination), QByteArrayLiteral("old bytes"));

    // The name on disk, read from the folder itself, is the exact byte string.
    QVERIFY2(rawNamesIn(destPath()).contains(keptName),
             "the kept copy is not under the exact bytes");

    QTRY_VERIFY_WITH_TIMEOUT(window.statusBar()->currentMessage().contains(QStringLiteral("Done")),
                             5000);
    // The journal kept the kept-both name, so Undo removes only that copy.
    runCommand(QStringLiteral("edit.undo"));
    QTRY_VERIFY_WITH_TIMEOUT(::access(kept.constData(), F_OK) != 0, 5000);
    QCOMPARE(readRawBytes(destination), QByteArrayLiteral("old bytes"));
    window.close();
#endif
}

// The drag-start decision is the production one: `startDrag` calls it and
// returns before a drag object exists. A raw name cancels the drag and the
// sentence reaches the window's status line through Panel::messageRequested;
// an ordinary name still drags, and no URL is ever built for the raw one.
void TestPreviewWindow::draggingARawNameIsRefused()
{
#if !defined(Q_OS_UNIX)
    QSKIP("Windows has no byte-only file names");
#else
    const QByteArray raw = RawName::path(QFile::encodeName(sourcePath()),
                                        QByteArrayLiteral("raw-drag-\xff.txt"));
    if (!makeRawFile(raw, QByteArrayLiteral("drag")))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");
    QVERIFY(writeFile(QDir(sourcePath()).filePath(QStringLiteral("plain.txt")),
                      QByteArrayLiteral("plain")));

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 2, 5000);

    // Nothing an earlier case left on the clipboard may look like a payload
    // this decision built.
    QApplication::clipboard()->clear();

    QSignalSpy refused(panel->view(), &ListerView::dragRefused);
    QSignalSpy message(panel, &Panel::messageRequested);

    // An ordinary name is allowed to start a drag, and says nothing.
    selectRow(panel, rowOf(panel, QStringLiteral("plain.txt")));
    QVERIFY(!panel->view()->refuseDragForRawNames());
    QCOMPARE(refused.count(), 0);
    QCOMPARE(message.count(), 0);

    // The raw name cancels the drag before any payload exists.
    selectRow(panel, rowOf(panel, QStringLiteral("raw-drag-\\xFF.txt")));
    QVERIFY(panel->view()->refuseDragForRawNames());
    QCOMPARE(refused.count(), 1);
    QCOMPARE(message.count(), 1);

    // The exact sentence, out of the one place that writes it.
    const QString expected = QStringLiteral(
        "raw-drag-\\xFF.txt has a name that is not valid UTF-8; dragging is not "
        "supported for it.");
    QCOMPARE(refused.first().first().toString(), expected);
    QCOMPARE(message.first().first().toString(), expected);
    QCOMPARE(window.statusBar()->currentMessage(), expected);

    // The decision never built a URL, so nothing reached the clipboard.
    const QMimeData *clipboard = QApplication::clipboard()->mimeData();
    QVERIFY(!clipboard || !clipboard->hasUrls());
    window.close();
#endif
}

// Restoring from the trash reads the recorded bytes of Path=, so the name that
// comes back is the one that went in.
void TestPreviewWindow::trashRestorePutsTheExactBytesBack()
{
#if defined(Q_OS_MACOS) || !defined(Q_OS_UNIX)
    QSKIP("This case checks the freedesktop trash layout and bytes in names.");
#else
    const QByteArray source = RawName::path(QFile::encodeName(sourcePath()),
                                           QByteArrayLiteral("raw-restore-\xff.txt"));
    if (!makeRawFile(source, QByteArrayLiteral("from the trash")))
        QSKIP("this filesystem does not accept a name that is not valid UTF-8");

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 5000);
    selectRow(panel, rowOf(panel, QStringLiteral("raw-restore-\\xFF.txt")));

    runCommand(QStringLiteral("file.trash"));
    QTRY_VERIFY_WITH_TIMEOUT(::access(source.constData(), F_OK) != 0, 5000);

    const QDir files(QDir(m_config.path()).filePath(QStringLiteral("Trash/files")));
    const QStringList stored = files.entryList(QDir::Files | QDir::NoDotAndDotDot);
    QCOMPARE(stored.size(), 1);

    // This is the path the Restore command takes for an entry selected inside
    // the trash folder.
    QString error;
    QVERIFY2(FileOps::restoreLocalPaths({files.filePath(stored.first())}, nullptr, &error),
             qPrintable(error));
    QVERIFY(::access(source.constData(), F_OK) == 0);
    QCOMPARE(readRawBytes(source), QByteArrayLiteral("from the trash"));
    window.close();
#endif
}

// Sending a large folder to the trash on another filesystem copies it first.
// That work belongs on a worker thread: the command has to return while the copy
// runs, the progress window has to be up, and the window has to keep answering
// its own timer for the whole time.
void TestPreviewWindow::trashingALargeTreeKeepsTheWindowAnswering()
{
#if defined(Q_OS_MACOS) || !defined(Q_OS_UNIX)
    QSKIP("This case checks the freedesktop cross-filesystem copy into the home trash.");
#else
    QTemporaryDir big(QStringLiteral("/dev/shm/listista-trashjob-XXXXXX"));
    if (!big.isValid())
        QSKIP("this machine has no second filesystem to trash across");
    // Block the volume trash so the job takes the copy-into-home-trash path.
    TestPlatform::VolumeTrashBlock blocker(QStringLiteral("/dev/shm"));
    if (!blocker.blocked())
        QSKIP("this machine already has a volume trash on the second filesystem");
    const QString folder = QDir(big.path()).filePath(QStringLiteral("big"));
    QVERIFY(QDir().mkpath(folder));
    const int files = 600;
    for (int i = 0; i < files; ++i) {
        QVERIFY(writeFileOfSize(QDir(folder).filePath(QStringLiteral("f%1.bin").arg(i)), 128 * 1024));
    }

    QSettings settings;
    settings.setValue(QStringLiteral("startup/source"), QUrl::fromLocalFile(big.path()).toString());
    settings.sync();

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    panel->view()->selectAll();
    QCOMPARE(panel->selectedUris().size(), 1);

    WindowHeartbeat beat;
    QElapsedTimer command;
    beat.start();
    command.start();
    runCommand(QStringLiteral("file.trash"));
    const qint64 commandMs = command.elapsed();
    const bool stillThere = QFileInfo::exists(folder);
    const bool dialogAtReturn = operationDialogShown() != nullptr;
    const bool finished = waitFor([&folder] { return !QFileInfo::exists(folder); }, 120000);
    const qint64 stall = beat.worstMs();
    const int ticks = beat.ticks();
    beat.stop();
    qInfo("trash: the command returned after %lld ms, longest window stall %lld ms over %d ticks",
          commandMs, stall, ticks);

    QVERIFY2(finished, "the folder must reach the trash");
    QVERIFY2(stillThere, "the command must return before the copy has finished");
    QVERIFY2(dialogAtReturn, "the job must be running in the progress window while it copies");
    QVERIFY2(stall < 600, qPrintable(QStringLiteral("the window thread stalled for %1 ms").arg(stall)));
    QVERIFY2(commandMs < 500,
             qPrintable(QStringLiteral("the trash command blocked the window for %1 ms")
                            .arg(commandMs)));

    const QDir trashFiles(QDir(m_config.path()).filePath(QStringLiteral("Trash/files")));
    const QDir trashInfo(QDir(m_config.path()).filePath(QStringLiteral("Trash/info")));
    QVERIFY(QFileInfo(trashFiles.filePath(QStringLiteral("big"))).isDir());
    QVERIFY(QFileInfo::exists(trashInfo.filePath(QStringLiteral("big.trashinfo"))));
    window.close();
#endif
}

// Stopping a trash job that is still copying must leave nothing behind: no copy
// in the trash without the record that can bring it back, and no half-removed
// folder where it was.
void TestPreviewWindow::cancellingALargeTrashLeavesNoEntryWithoutARecord()
{
#if defined(Q_OS_MACOS) || !defined(Q_OS_UNIX)
    QSKIP("This case checks the freedesktop cross-filesystem copy into the home trash.");
#else
    QTemporaryDir big(QStringLiteral("/dev/shm/listista-trashjob-XXXXXX"));
    if (!big.isValid())
        QSKIP("this machine has no second filesystem to trash across");
    // Block the volume trash so the job takes the copy-into-home-trash path.
    TestPlatform::VolumeTrashBlock blocker(QStringLiteral("/dev/shm"));
    if (!blocker.blocked())
        QSKIP("this machine already has a volume trash on the second filesystem");
    const QString folder = QDir(big.path()).filePath(QStringLiteral("big"));
    QVERIFY(QDir().mkpath(folder));
    const int files = 600;
    for (int i = 0; i < files; ++i) {
        QVERIFY(writeFileOfSize(QDir(folder).filePath(QStringLiteral("f%1.bin").arg(i)), 128 * 1024));
    }

    QSettings settings;
    settings.setValue(QStringLiteral("startup/source"), QUrl::fromLocalFile(big.path()).toString());
    settings.sync();

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    panel->view()->selectAll();
    QCOMPARE(panel->selectedUris().size(), 1);

    runCommand(QStringLiteral("file.trash"));
    QVERIFY2(waitFor([] { return operationDialogShown() != nullptr; }, 5000),
             "a trash job must show the progress window it can be stopped from");

    const QDir trashFiles(QDir(m_config.path()).filePath(QStringLiteral("Trash/files")));
    // It has started writing the copy when its folder appears.
    waitFor([&trashFiles] { return QFileInfo::exists(trashFiles.filePath(QStringLiteral("big"))); },
            10000);
    OperationDialog *dialog = operationDialogShown();
    QVERIFY(dialog);
    QMetaObject::invokeMethod(dialog, "cancelRequested", Qt::DirectConnection);
    QVERIFY2(waitFor([] { return operationDialogShown() == nullptr; }, 120000),
             "the job must stop when it is cancelled");

    const QDir trashInfo(QDir(m_config.path()).filePath(QStringLiteral("Trash/info")));
    const QStringList stored = trashFiles.entryList(QDir::AllEntries | QDir::NoDotAndDotDot
                                                    | QDir::Hidden | QDir::System);
    const QStringList records = trashInfo.entryList(QDir::Files | QDir::Hidden);
    for (const QString &name : stored) {
        QVERIFY2(records.contains(name + QStringLiteral(".trashinfo")),
                 qPrintable(QStringLiteral("%1 is in the trash without its record").arg(name)));
    }

    // Either the folder reached the trash whole, or it is still where it was
    // with every file in it. Nothing in between.
    const bool trashed = stored.contains(QStringLiteral("big"));
    const bool whole = QFileInfo::exists(folder)
        && QDir(folder).entryList(QDir::Files | QDir::NoDotAndDotDot).size() == files;
    QVERIFY2(trashed || whole,
             "a cancelled trash must leave the folder whole, or fully in the trash with its "
             "record");
    window.close();
#endif
}

// Emptying the recovery bin deletes every stored entry. That belongs on a worker
// thread too: the command has to return while the delete runs, and the window
// has to keep answering.
void TestPreviewWindow::emptyingDeletedFilesKeepsTheWindowAnswering()
{
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    QSKIP("This case drives the freedesktop home trash and empty-trash command.");
#endif
    QTemporaryDir stash;
    QVERIFY(stash.isValid());
    const int entries = 600;
    QStringList paths;
    for (int i = 0; i < entries; ++i) {
        const QString folder = QDir(stash.path()).filePath(QStringLiteral("entry-%1").arg(i));
        QVERIFY(QDir().mkpath(folder));
        for (int part = 0; part < 10; ++part) {
            QVERIFY(writeFileOfSize(QDir(folder).filePath(QStringLiteral("part-%1.bin").arg(part)),
                                    1024));
        }
        paths.append(folder);
    }

    MainWindow window{QString()};
    const FileOps::TrashResult moved = FileOps::moveToTrashDetailed(paths);
    QCOMPARE(moved.failed.size(), 0);
    QCOMPARE(moved.trashed.size(), entries);

    // The window's own "Empty trash" moves them into the recovery bin, which is
    // already a task, so the bin is ready before the case takes its time.
    answerNextQuestion();
    runCommand(QStringLiteral("file.emptyTrash"));
    // storedCount() only reads folder names; list() would walk every stored
    // file, and this test must not be the thing that stalls the window thread.
    QTRY_COMPARE_WITH_TIMEOUT(RecoveryBin::storedCount(), entries, 120000);

    WindowHeartbeat beat;
    QElapsedTimer command;
    answerNextQuestion();
    beat.start();
    command.start();
    runCommand(QStringLiteral("file.emptyRecovery"));
    const qint64 commandMs = command.elapsed();
    const bool stillFilled = RecoveryBin::storedCount() > 0;
    const bool emptied = waitFor([] { return RecoveryBin::storedCount() == 0; }, 120000);
    const qint64 stall = beat.worstMs();
    const int ticks = beat.ticks();
    beat.stop();
    qInfo("empty deleted files: the command returned after %lld ms, longest window stall %lld ms "
          "ending at %lld ms, over %d ticks",
          commandMs, stall, beat.worstAtMs(), ticks);

    QVERIFY2(emptied, "every stored entry must go");
    QVERIFY2(stillFilled, "the command must return before the bin is empty");
    QVERIFY2(stall < 600, qPrintable(QStringLiteral("the window thread stalled for %1 ms").arg(stall)));
    QVERIFY2(commandMs < 500,
             qPrintable(QStringLiteral("emptying the bin blocked the window for %1 ms")
                            .arg(commandMs)));
    window.close();
}

// Duplicate copies the selected items, folders included, so it is as long a
// copy as any transfer. It belongs on a worker thread: the command has to return
// while the copy runs, with the progress window up, and the window has to keep
// answering its own timer for the whole time.
void TestPreviewWindow::duplicatingALargeFolderKeepsTheWindowAnswering()
{
    QTemporaryDir big(QStringLiteral("/dev/shm/listista-dupjob-XXXXXX"));
    if (!big.isValid())
        QSKIP("this machine has no /dev/shm to hold a large fixture");
    const QString folder = QDir(big.path()).filePath(QStringLiteral("big"));
    QVERIFY(QDir().mkpath(folder));
    const int files = 8;
    const int each = 50 * 1024 * 1024;
    for (int i = 0; i < files; ++i) {
        QVERIFY(writeFileOfSize(QDir(folder).filePath(QStringLiteral("f%1.bin").arg(i)), each));
    }
    const qint64 fullBytes = qint64(files) * each;
    const QString copy = QDir(big.path()).filePath(QStringLiteral("big copy"));

    QSettings settings;
    settings.setValue(QStringLiteral("startup/source"), QUrl::fromLocalFile(big.path()).toString());
    settings.sync();

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    panel->view()->selectAll();
    QCOMPARE(panel->selectedUris().size(), 1);

    WindowHeartbeat beat;
    QElapsedTimer command;
    beat.start();
    command.start();
    runCommand(QStringLiteral("file.duplicate"));
    const qint64 commandMs = command.elapsed();
    const bool stillCopying = folderBytes(copy) < fullBytes;
    const bool dialogAtReturn = operationDialogShown() != nullptr;
    const bool finished
        = waitFor([&copy, fullBytes] { return folderBytes(copy) == fullBytes; }, 120000)
        && waitFor([] { return operationDialogShown() == nullptr; }, 120000);
    const qint64 stall = beat.worstMs();
    const int ticks = beat.ticks();
    beat.stop();
    qInfo("duplicate: the command returned after %lld ms, longest window stall %lld ms over %d ticks",
          commandMs, stall, ticks);

    QVERIFY2(finished, "the folder must be duplicated whole");
    QVERIFY2(stillCopying, "the command must return before the copy has finished");
    QVERIFY2(dialogAtReturn, "the job must be running in the progress window while it copies");
    QVERIFY2(stall < 600, qPrintable(QStringLiteral("the window thread stalled for %1 ms").arg(stall)));
    QVERIFY2(commandMs < 500,
             qPrintable(QStringLiteral("the duplicate command blocked the window for %1 ms")
                            .arg(commandMs)));

    QCOMPARE(QDir(copy).entryList(QDir::Files | QDir::NoDotAndDotDot).size(), files);
    QCOMPARE(folderBytes(folder), fullBytes);
    window.close();
}

// Stopping a duplicate that is still being copied must leave no half-made copy
// behind, and the original must be untouched.
void TestPreviewWindow::cancellingADuplicateLeavesNoHalfCopy()
{
    QTemporaryDir big(QStringLiteral("/dev/shm/listista-dupjob-XXXXXX"));
    if (!big.isValid())
        QSKIP("this machine has no /dev/shm to hold a large fixture");
    const QString folder = QDir(big.path()).filePath(QStringLiteral("big"));
    QVERIFY(QDir().mkpath(folder));
    const int files = 8;
    const int each = 50 * 1024 * 1024;
    for (int i = 0; i < files; ++i) {
        QVERIFY(writeFileOfSize(QDir(folder).filePath(QStringLiteral("f%1.bin").arg(i)), each));
    }
    const qint64 fullBytes = qint64(files) * each;
    const QString copy = QDir(big.path()).filePath(QStringLiteral("big copy"));

    QSettings settings;
    settings.setValue(QStringLiteral("startup/source"), QUrl::fromLocalFile(big.path()).toString());
    settings.sync();

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    panel->view()->selectAll();
    QCOMPARE(panel->selectedUris().size(), 1);

    runCommand(QStringLiteral("file.duplicate"));
    QVERIFY2(waitFor([] { return operationDialogShown() != nullptr; }, 5000),
             "a duplicate job must show the progress window it can be stopped from");

    // Wait until the copy has started writing, so the cancel lands mid-copy.
    waitFor([&copy] { return QFileInfo::exists(copy); }, 10000);
    OperationDialog *dialog = operationDialogShown();
    QVERIFY(dialog);
    QMetaObject::invokeMethod(dialog, "cancelRequested", Qt::DirectConnection);
    QVERIFY2(waitFor([] { return operationDialogShown() == nullptr; }, 120000),
             "the job must stop when it is cancelled");

    QVERIFY2(!QFileInfo::exists(copy),
             "a cancelled duplicate must leave no half-made copy behind");
    QCOMPARE(folderBytes(folder), fullBytes);
    QCOMPARE(QDir(folder).entryList(QDir::Files | QDir::NoDotAndDotDot).size(), files);
    window.close();
}

// Extract lists the archive's members before it copies anything, and listing a
// compressed archive decompresses the whole file. That listing belongs on a
// worker thread like the copy: the command has to return while the members are
// read, with the progress window up, and the window has to keep answering.
void TestPreviewWindow::extractingALargeArchiveKeepsTheWindowAnswering()
{
    QTemporaryDir big(QStringLiteral("/dev/shm/listista-extractjob-XXXXXX"));
    if (!big.isValid())
        QSKIP("this machine has no /dev/shm to hold a large archive");
    const QString archive = QDir(big.path()).filePath(QStringLiteral("big.tar.bz2"));
    // Big enough that listing it takes over a second on a fast machine: a
    // bzip2 stream has to be decompressed whole to find the next member.
    const qint64 memberBytes = 320LL * 1024 * 1024;
    QVERIFY2(writeZeroTarBz2(archive, QStringLiteral("big.bin"), memberBytes),
             "could not build the test archive");
    const QString result = QDir(big.path()).filePath(QStringLiteral("big extracted/big.bin"));

    QSettings settings;
    settings.setValue(QStringLiteral("startup/source"), QUrl::fromLocalFile(big.path()).toString());
    settings.sync();

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    panel->view()->selectAll();
    QCOMPARE(panel->selectedUris().size(), 1);

    UnexpectedBoxGuard guard;
    WindowHeartbeat beat;
    QElapsedTimer command;
    beat.start();
    command.start();
    runCommand(QStringLiteral("file.extract"));
    const qint64 commandMs = command.elapsed();
    const bool stillWorking = QFileInfo(result).size() < memberBytes;
    const bool dialogAtReturn = operationDialogShown() != nullptr;
    const bool finished
        = waitFor([&result, memberBytes] {
              return QFileInfo(result).exists() && QFileInfo(result).size() == memberBytes;
          }, 120000)
        && waitFor([] { return operationDialogShown() == nullptr; }, 120000);
    const qint64 stall = beat.worstMs();
    const int ticks = beat.ticks();
    beat.stop();
    qInfo("extract: the command returned after %lld ms, longest window stall %lld ms over %d ticks",
          commandMs, stall, ticks);

    QVERIFY2(finished, "the archive must be extracted whole");
    QVERIFY2(stillWorking, "the command must return before the archive is listed and extracted");
    QVERIFY2(dialogAtReturn, "the listing must run in the progress window");
    QVERIFY2(stall < 600, qPrintable(QStringLiteral("the window thread stalled for %1 ms").arg(stall)));
    QVERIFY2(commandMs < 500,
             qPrintable(QStringLiteral("the extract command blocked the window for %1 ms")
                            .arg(commandMs)));

    // The archive is untouched and the member is the only thing extracted.
    QVERIFY2(guard.text.isEmpty(), qPrintable(guard.text));
    QVERIFY(QFileInfo(archive).exists());
    QCOMPARE(QDir(QDir(big.path()).filePath(QStringLiteral("big extracted")))
                 .entryList(QDir::Files | QDir::NoDotAndDotDot)
                 .size(),
             1);
    window.close();
}

// Cancel that lands while the members are still being listed must stop the
// listing at once: no folder is created, no member is written, and the archive
// is left exactly as it was.
void TestPreviewWindow::cancellingALargeArchiveListingLeavesItUntouched()
{
    QTemporaryDir big(QStringLiteral("/dev/shm/listista-extractjob-XXXXXX"));
    if (!big.isValid())
        QSKIP("this machine has no /dev/shm to hold a large archive");
    const QString archive = QDir(big.path()).filePath(QStringLiteral("big.tar.bz2"));
    const qint64 memberBytes = 320LL * 1024 * 1024;
    QVERIFY2(writeZeroTarBz2(archive, QStringLiteral("big.bin"), memberBytes),
             "could not build the test archive");
    QFile original(archive);
    QVERIFY(original.open(QIODevice::ReadOnly));
    const QByteArray before = QCryptographicHash::hash(original.readAll(), QCryptographicHash::Sha256);
    original.close();

    QSettings settings;
    settings.setValue(QStringLiteral("startup/source"), QUrl::fromLocalFile(big.path()).toString());
    settings.sync();

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    panel->view()->selectAll();
    QCOMPARE(panel->selectedUris().size(), 1);

    UnexpectedBoxGuard guard;
    QElapsedTimer command;
    command.start();
    runCommand(QStringLiteral("file.extract"));
    const qint64 commandMs = command.elapsed();
    QPointer<OperationDialog> dialog = operationDialogShown();
    QVERIFY2(dialog, "the listing must show the progress window it can be stopped from");

    // Let the reader get into the archive, then stop it while it lists.
    QElapsedTimer headStart;
    headStart.start();
    while (headStart.elapsed() < 150)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    QVERIFY2(dialog && dialog->isVisible(),
             "the listing finished before the cancel could land on it");
    QElapsedTimer cancelClock;
    cancelClock.start();
    QMetaObject::invokeMethod(dialog.data(), "cancelRequested", Qt::DirectConnection);
    const bool stopped = waitFor([] { return operationDialogShown() == nullptr; }, 5000);
    const qint64 cancelMs = cancelClock.elapsed();
    qInfo("cancel extract: the command returned after %lld ms, the listing stopped in %lld ms",
          commandMs, cancelMs);

    QVERIFY2(commandMs < 500,
             qPrintable(QStringLiteral("the extract command blocked the window for %1 ms")
                            .arg(commandMs)));
    QVERIFY2(stopped, "the listing must stop when it is cancelled");
    QVERIFY2(cancelMs < 600,
             qPrintable(QStringLiteral("cancel took %1 ms, so it waited for the whole listing")
                            .arg(cancelMs)));

    // Nothing was created next to the archive, and the archive's bytes are the
    // same as before.
    QVERIFY2(guard.text.isEmpty(), qPrintable(guard.text));
    const QStringList entries = QDir(big.path()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot
                                                           | QDir::Hidden | QDir::System);
    QCOMPARE(entries, QStringList{QStringLiteral("big.tar.bz2")});
    QVERIFY(original.open(QIODevice::ReadOnly));
    QCOMPARE(QCryptographicHash::hash(original.readAll(), QCryptographicHash::Sha256), before);
    window.close();
}

// A member of a compressed archive is read by decompressing the archive down
// to it. Moving the cursor onto a large member must not read it on the window
// thread: the pane says it is loading and the read runs in the progress window
// the other long jobs use.
void TestPreviewWindow::previewingALargeArchiveMemberKeepsTheWindowAnswering()
{
    QTemporaryDir big(QStringLiteral("/dev/shm/listista-previewjob-XXXXXX"));
    if (!big.isValid())
        QSKIP("this machine has no /dev/shm to hold a large archive");
    const QString archive = QDir(big.path()).filePath(QStringLiteral("big.tar.bz2"));
    // Big enough that reading the member takes over a second on a fast machine.
    const qint64 memberBytes = 256LL * 1024 * 1024;
    QVERIFY2(writeZeroTarBz2(archive, QStringLiteral("big.bin"), memberBytes),
             "could not build the test archive");

    QSettings settings;
    settings.setValue(QStringLiteral("startup/source"), QUrl::fromLocalFile(big.path()).toString());
    settings.sync();

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    panel->setUri(VfsUri::archiveUriFor(QUrl::fromLocalFile(archive).toString()));
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 30000);
    const int row = rowOf(panel, QStringLiteral("big.bin"));
    QVERIFY2(row >= 0, "the archive's member must be listed");

    panel->view()->selectionModel()->clear();
    panel->view()->setCurrentIndex(QModelIndex());

    UnexpectedBoxGuard guard;
    WindowHeartbeat beat;
    QElapsedTimer command;
    beat.start();
    command.start();
    selectRow(panel, row);
    const qint64 commandMs = command.elapsed();
    const bool loadingAtReturn = previewText(panel).contains(QStringLiteral("Loading"));
    const bool dialogAtReturn = operationDialogShown() != nullptr;
    const bool finished
        = waitFor(
              [panel] {
                  return !previewText(panel).contains(QStringLiteral("Loading"))
                      && previewText(panel).contains(QStringLiteral("big.bin"));
              },
              120000)
        && waitFor([] { return operationDialogShown() == nullptr; }, 120000);
    const qint64 stall = beat.worstMs();
    const int ticks = beat.ticks();
    beat.stop();
    qInfo("archive preview: moving onto the member returned in %lld ms, longest window stall "
          "%lld ms over %d ticks",
          commandMs, stall, ticks);

    QVERIFY2(guard.text.isEmpty(), qPrintable(guard.text));
    QVERIFY2(finished, "the member's preview must arrive");
    QVERIFY2(loadingAtReturn, "the pane must say it is loading while the member is read");
    QVERIFY2(dialogAtReturn, "reading the member must show the progress window");
    QVERIFY2(stall < 600, qPrintable(QStringLiteral("the window thread stalled for %1 ms").arg(stall)));
    QVERIFY2(commandMs < 500,
             qPrintable(QStringLiteral("moving onto the member blocked the window for %1 ms")
                            .arg(commandMs)));
    QVERIFY2(previewTempLeftovers().isEmpty(),
             qPrintable(previewTempLeftovers().join(QStringLiteral(", "))));
    QVERIFY(QFileInfo(archive).exists());
    window.close();
}

// Stopping a member's preview mid-read must close the progress window at once,
// leave no temporary file behind, and leave the archive's bytes as they were.
void TestPreviewWindow::cancellingAnArchiveMemberPreviewLeavesTheArchiveUntouched()
{
    QTemporaryDir big(QStringLiteral("/dev/shm/listista-previewjob-XXXXXX"));
    if (!big.isValid())
        QSKIP("this machine has no /dev/shm to hold a large archive");
    const QString archive = QDir(big.path()).filePath(QStringLiteral("big.tar.bz2"));
    const qint64 memberBytes = 256LL * 1024 * 1024;
    // A PNG signature makes the member a picture, and a picture has to be read
    // whole to be decoded, so this read is long enough to be stopped halfway.
    QVERIFY2(writeTarBz2WithHead(archive, QStringLiteral("photo.png"), memberBytes,
                                 pngSignature(), '\0'),
             "could not build the test archive");
    QFile original(archive);
    QVERIFY(original.open(QIODevice::ReadOnly));
    const QByteArray before = QCryptographicHash::hash(original.readAll(), QCryptographicHash::Sha256);
    original.close();
    const qint64 archiveBytes = QFileInfo(archive).size();

    QSettings settings;
    settings.setValue(QStringLiteral("startup/source"), QUrl::fromLocalFile(big.path()).toString());
    settings.sync();

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    panel->setUri(VfsUri::archiveUriFor(QUrl::fromLocalFile(archive).toString()));
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 30000);
    const int row = rowOf(panel, QStringLiteral("photo.png"));
    QVERIFY2(row >= 0, "the archive's member must be listed");
    panel->view()->selectionModel()->clear();
    panel->view()->setCurrentIndex(QModelIndex());

    UnexpectedBoxGuard guard;
    QElapsedTimer command;
    command.start();
    selectRow(panel, row);
    const qint64 commandMs = command.elapsed();
    QPointer<OperationDialog> dialog = operationDialogShown();
    QVERIFY2(dialog, "reading the member must show the progress window it can be stopped from");

    // Let the reader get into the member, then stop it while it is read.
    QElapsedTimer headStart;
    headStart.start();
    while (headStart.elapsed() < 150)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    QVERIFY2(dialog && dialog->isVisible(),
             "the read finished before the cancel could land on it");
    QElapsedTimer cancelClock;
    cancelClock.start();
    QMetaObject::invokeMethod(dialog.data(), "cancelRequested", Qt::DirectConnection);
    const bool stopped = waitFor([] { return operationDialogShown() == nullptr; }, 5000);
    const qint64 cancelMs = cancelClock.elapsed();
    const bool cancelledShown
        = waitFor([panel] { return previewText(panel).contains(QStringLiteral("Preview cancelled")); },
                  5000);
    qInfo("cancel archive preview: moving onto the member returned in %lld ms, the read stopped "
          "in %lld ms",
          commandMs, cancelMs);

    QVERIFY2(guard.text.isEmpty(), qPrintable(guard.text));
    QVERIFY2(commandMs < 500,
             qPrintable(QStringLiteral("moving onto the member blocked the window for %1 ms")
                            .arg(commandMs)));
    QVERIFY2(stopped, "the read must stop when it is cancelled");
    QVERIFY2(cancelMs < 600,
             qPrintable(QStringLiteral("cancel took %1 ms, so it waited for the whole member")
                            .arg(cancelMs)));
    QVERIFY2(cancelledShown, qPrintable(previewText(panel)));
    QVERIFY2(previewTempLeftovers().isEmpty(),
             qPrintable(previewTempLeftovers().join(QStringLiteral(", "))));

    // The archive is untouched: same size, same bytes, no new file beside it.
    QCOMPARE(QFileInfo(archive).size(), archiveBytes);
    QVERIFY(original.open(QIODevice::ReadOnly));
    QCOMPARE(QCryptographicHash::hash(original.readAll(), QCryptographicHash::Sha256), before);
    QCOMPARE(QDir(big.path()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden
                                        | QDir::System),
             QStringList{QStringLiteral("big.tar.bz2")});
    window.close();
}

// The same for a file on a server: the download runs off the window thread in
// the progress window, and the pane shows the file once it has arrived.
void TestPreviewWindow::previewingASlowRemoteFileKeepsTheWindowAnswering()
{
    QTemporaryDir remote;
    QVERIFY(remote.isValid());
    const QString remoteSource = QDir(remote.path()).filePath(QStringLiteral("huge.png"));
    // A PNG signature makes the entry a picture, which the preview reads whole
    // to decode; the download takes about a second at this pace.
    QVERIFY(writeBinaryFile(remoteSource, 6 * 1024 * 1024, pngSignature()));
    Vfs::instance().addBackend(std::make_shared<SlowRemoteBackend>(remoteSource, 96, 10));

    QSettings settings;
    settings.setValue(QStringLiteral("startup/source"), QStringLiteral("sftp://testhost/big"));
    settings.sync();

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    const int row = rowOf(panel, QStringLiteral("huge.png"));
    QVERIFY2(row >= 0, "the server's file must be listed");
    panel->view()->selectionModel()->clear();
    panel->view()->setCurrentIndex(QModelIndex());

    UnexpectedBoxGuard guard;
    WindowHeartbeat beat;
    QElapsedTimer command;
    beat.start();
    command.start();
    selectRow(panel, row);
    const qint64 commandMs = command.elapsed();
    const bool loadingAtReturn = previewText(panel).contains(QStringLiteral("Loading"));
    const bool dialogAtReturn = operationDialogShown() != nullptr;
    const bool finished
        = waitFor(
              [panel] {
                  return !previewText(panel).contains(QStringLiteral("Loading"))
                      && previewText(panel).contains(QStringLiteral("huge.png"));
              },
              60000)
        && waitFor([] { return operationDialogShown() == nullptr; }, 60000);
    const qint64 stall = beat.worstMs();
    const int ticks = beat.ticks();
    beat.stop();
    qInfo("remote preview: moving onto the file returned in %lld ms, longest window stall "
          "%lld ms over %d ticks",
          commandMs, stall, ticks);

    QVERIFY2(guard.text.isEmpty(), qPrintable(guard.text));
    QVERIFY2(finished, qPrintable(previewText(panel)));
    QVERIFY2(loadingAtReturn, "the pane must say it is loading while the file downloads");
    QVERIFY2(dialogAtReturn, "the download must show the progress window");
    QVERIFY2(stall < 600, qPrintable(QStringLiteral("the window thread stalled for %1 ms").arg(stall)));
    QVERIFY2(commandMs < 500,
             qPrintable(QStringLiteral("moving onto the file blocked the window for %1 ms")
                            .arg(commandMs)));
    QVERIFY2(previewTempLeftovers().isEmpty(),
             qPrintable(previewTempLeftovers().join(QStringLiteral(", "))));
    window.close();
}

// Stopping a remote preview mid-download closes the progress window at once and
// removes the part of the file that was downloaded.
void TestPreviewWindow::cancellingASlowRemotePreviewLeavesNoTempFile()
{
    QTemporaryDir remote;
    QVERIFY(remote.isValid());
    const QString remoteSource = QDir(remote.path()).filePath(QStringLiteral("huge.png"));
    QVERIFY(writeBinaryFile(remoteSource, 6 * 1024 * 1024, pngSignature()));
    Vfs::instance().addBackend(std::make_shared<SlowRemoteBackend>(remoteSource, 96, 10));

    QSettings settings;
    settings.setValue(QStringLiteral("startup/source"), QStringLiteral("sftp://testhost/big"));
    settings.sync();

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    const int row = rowOf(panel, QStringLiteral("huge.png"));
    QVERIFY2(row >= 0, "the server's file must be listed");
    panel->view()->selectionModel()->clear();
    panel->view()->setCurrentIndex(QModelIndex());

    UnexpectedBoxGuard guard;
    QElapsedTimer command;
    command.start();
    selectRow(panel, row);
    const qint64 commandMs = command.elapsed();
    QPointer<OperationDialog> dialog = operationDialogShown();
    QVERIFY2(dialog, "the download must show the progress window it can be stopped from");

    QElapsedTimer headStart;
    headStart.start();
    while (headStart.elapsed() < 150)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    QVERIFY2(dialog && dialog->isVisible(),
             "the download finished before the cancel could land on it");
    QElapsedTimer cancelClock;
    cancelClock.start();
    QMetaObject::invokeMethod(dialog.data(), "cancelRequested", Qt::DirectConnection);
    const bool stopped = waitFor([] { return operationDialogShown() == nullptr; }, 5000);
    const qint64 cancelMs = cancelClock.elapsed();
    const bool cancelledShown
        = waitFor([panel] { return previewText(panel).contains(QStringLiteral("Preview cancelled")); },
                  5000);
    qInfo("cancel remote preview: moving onto the file returned in %lld ms, the download "
          "stopped in %lld ms",
          commandMs, cancelMs);

    QVERIFY2(guard.text.isEmpty(), qPrintable(guard.text));
    QVERIFY2(commandMs < 500,
             qPrintable(QStringLiteral("moving onto the file blocked the window for %1 ms")
                            .arg(commandMs)));
    QVERIFY2(stopped, "the download must stop when it is cancelled");
    QVERIFY2(cancelMs < 600,
             qPrintable(QStringLiteral("cancel took %1 ms, so it waited for the whole download")
                            .arg(cancelMs)));
    QVERIFY2(cancelledShown, qPrintable(previewText(panel)));
    QVERIFY2(previewTempLeftovers().isEmpty(),
             qPrintable(previewTempLeftovers().join(QStringLiteral(", "))));
    window.close();
}

// Pause in the progress window must hold the download where it is: the
// temporary file stops growing, and Resume lets the preview finish.
void TestPreviewWindow::pausingASlowRemotePreviewHoldsItAndResumes()
{
    QTemporaryDir remote;
    QVERIFY(remote.isValid());
    const QString remoteSource = QDir(remote.path()).filePath(QStringLiteral("huge.png"));
    QVERIFY(writeBinaryFile(remoteSource, 6 * 1024 * 1024, pngSignature()));
    // About 1.5 seconds to download, so a pause in the middle holds plenty back.
    Vfs::instance().addBackend(std::make_shared<SlowRemoteBackend>(remoteSource, 96, 15));

    QSettings settings;
    settings.setValue(QStringLiteral("startup/source"), QStringLiteral("sftp://testhost/big"));
    settings.sync();

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    const int row = rowOf(panel, QStringLiteral("huge.png"));
    QVERIFY2(row >= 0, "the server's file must be listed");
    panel->view()->selectionModel()->clear();
    panel->view()->setCurrentIndex(QModelIndex());

    UnexpectedBoxGuard guard;
    selectRow(panel, row);
    QPointer<OperationDialog> dialog = operationDialogShown();
    QVERIFY2(dialog, "the download must show the progress window it can be paused from");
    const auto downloaded = []() -> qint64 {
        const QStringList files = previewTempLeftovers();
        return files.size() == 1 ? QFileInfo(QDir(QDir::tempPath()).filePath(files.first())).size()
                                 : -1;
    };
    QVERIFY2(waitFor([downloaded] { return downloaded() > 0; }, 5000),
             "the download must start writing its temporary file");

    QMetaObject::invokeMethod(dialog.data(), "pauseRequested", Qt::DirectConnection,
                              Q_ARG(bool, true));
    // Let the worker reach its next step and stay there.
    waitFor([] { return false; }, 150);
    const qint64 heldAt = downloaded();
    QVERIFY2(heldAt > 0 && heldAt < 6 * 1024 * 1024,
             qPrintable(QStringLiteral("paused after %1 bytes").arg(heldAt)));
    QVERIFY2(dialog && dialog->isVisible(), "a paused download keeps its progress window");
    waitFor([] { return false; }, 350);
    const qint64 later = downloaded();
    QVERIFY2(later == heldAt,
             qPrintable(QStringLiteral("the paused download grew from %1 to %2 bytes")
                            .arg(heldAt)
                            .arg(later)));
    QVERIFY2(previewText(panel).contains(QStringLiteral("Loading")),
             "the pane keeps saying the preview is loading while paused");

    QMetaObject::invokeMethod(dialog.data(), "pauseRequested", Qt::DirectConnection,
                              Q_ARG(bool, false));
    const bool finished
        = waitFor(
              [panel] {
                  return !previewText(panel).contains(QStringLiteral("Loading"))
                      && previewText(panel).contains(QStringLiteral("huge.png"));
              },
              60000)
        && waitFor([] { return operationDialogShown() == nullptr; }, 60000);
    QVERIFY2(guard.text.isEmpty(), qPrintable(guard.text));
    QVERIFY2(finished, qPrintable(previewText(panel)));
    QVERIFY2(previewTempLeftovers().isEmpty(),
             qPrintable(previewTempLeftovers().join(QStringLiteral(", "))));
    window.close();
}

// Decoding a large picture for the pane also belongs off the window thread: a
// camera-sized image took the window thread away until it was decoded.
void TestPreviewWindow::previewingAHugeImageKeepsTheWindowAnswering()
{
    const QString imagePath = QDir(sourcePath()).filePath(QStringLiteral("huge.png"));
    {
        // 30 megapixels of lossless rows: decoding the whole picture takes a
        // noticeable part of a second, and the pane only shows a small strip
        // of it. It stays under Qt's 128 MB image allocation limit, so the
        // picture is a real one and not one the reader refuses outright.
        QImage picture(6000, 5000, QImage::Format_RGB32);
        QVERIFY(!picture.isNull());
        picture.fill(QColor(30, 90, 160));
        QPainter painter(&picture);
        painter.setBrush(QColor(220, 180, 40));
        painter.setPen(Qt::NoPen);
        for (int i = 0; i < 40; ++i)
            painter.drawEllipse(QPoint((i * 733) % 6000, (i * 517) % 5000), 420, 300);
        painter.end();
        QVERIFY(picture.save(imagePath, "PNG"));
    }

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    const int row = rowOf(panel, QStringLiteral("huge.png"));
    QVERIFY2(row >= 0, "the picture must be listed");
    panel->view()->selectionModel()->clear();
    panel->view()->setCurrentIndex(QModelIndex());
    QLabel *pane = previewOf(panel);
    QVERIFY(pane);

    UnexpectedBoxGuard guard;
    WindowHeartbeat beat;
    QElapsedTimer command;
    beat.start();
    command.start();
    selectRow(panel, row);
    const qint64 commandMs = command.elapsed();
    const bool loadingAtReturn = previewText(panel).contains(QStringLiteral("Loading"));
    const bool dialogAtReturn = operationDialogShown() != nullptr;
    const bool decoded = waitFor([pane] { return !pane->pixmap().isNull(); }, 120000);
    const bool loadingGone
        = waitFor([panel] { return !previewText(panel).contains(QStringLiteral("Loading")); }, 5000);
    const qint64 stall = beat.worstMs();
    const int ticks = beat.ticks();
    beat.stop();
    qInfo("image preview: moving onto the picture returned in %lld ms, longest window stall "
          "%lld ms over %d ticks",
          commandMs, stall, ticks);

    QVERIFY2(guard.text.isEmpty(), qPrintable(guard.text));
    QVERIFY2(decoded, "the picture must be decoded for the pane");
    QVERIFY2(loadingGone, qPrintable(previewText(panel)));
    QVERIFY2(loadingAtReturn, "the pane must say it is loading while the picture is decoded");
    QVERIFY2(!dialogAtReturn, "decoding a picture of the local folder needs no progress window");
    QVERIFY2(stall < 600, qPrintable(QStringLiteral("the window thread stalled for %1 ms").arg(stall)));
    QVERIFY2(commandMs < 500,
             qPrintable(QStringLiteral("moving onto the picture blocked the window for %1 ms")
                            .arg(commandMs)));
    QVERIFY(previewText(panel).isEmpty());
    window.close();
}

// The pane shows the first lines of a text entry or the name and kind of any
// other, so neither needs more than a head of the entry. A huge text member of
// an archive must be previewed from that head alone, without unpacking the
// whole member to a temp file: the preview shows in well under the time the
// whole member takes to decompress, and no temp file is left behind.
void TestPreviewWindow::previewingALargeTextArchiveMemberReadsOnlyAHead()
{
    QTemporaryDir big(QStringLiteral("/dev/shm/listista-previewhead-XXXXXX"));
    if (!big.isValid())
        QSKIP("this machine has no /dev/shm to hold a large archive");
    const QString archive = QDir(big.path()).filePath(QStringLiteral("notes.tar.gz"));
    const QString member = QStringLiteral("notes.txt");
    // 512 MiB of text: reading it whole takes over a second even on a fast
    // machine, while its head arrives at once.
    const qint64 memberBytes = 512LL * 1024 * 1024;
    {
        const QString plain = QDir(big.path()).filePath(QStringLiteral("notes.txt"));
        QVERIFY(writeTextFile(plain, memberBytes));
        QVERIFY(writeTarGzFromFile(archive, member, plain));
        QVERIFY(QFile::remove(plain));
    }
    QFile original(archive);
    QVERIFY(original.open(QIODevice::ReadOnly));
    const QByteArray before = QCryptographicHash::hash(original.readAll(), QCryptographicHash::Sha256);
    original.close();

    QSettings settings;
    settings.setValue(QStringLiteral("startup/source"), QUrl::fromLocalFile(big.path()).toString());
    settings.sync();

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    panel->setUri(VfsUri::archiveUriFor(QUrl::fromLocalFile(archive).toString()));
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 30000);
    const int row = rowOf(panel, member);
    QVERIFY2(row >= 0, "the archive's member must be listed");
    panel->view()->selectionModel()->clear();
    panel->view()->setCurrentIndex(QModelIndex());

    UnexpectedBoxGuard guard;
    WindowHeartbeat beat;
    QElapsedTimer command;
    beat.start();
    command.start();
    selectRow(panel, row);
    const bool shown = waitFor(
        [panel] {
            return previewText(panel).contains(QStringLiteral("first line of the long notes file"));
        },
        120000);
    const qint64 shownMs = command.elapsed();
    const bool finished = waitFor([] { return operationDialogShown() == nullptr; }, 120000);
    const qint64 stall = beat.worstMs();
    const int ticks = beat.ticks();
    beat.stop();
    qInfo("archive text head: the preview showed after %lld ms, longest window stall %lld ms "
          "over %d ticks",
          shownMs, stall, ticks);

    QVERIFY2(guard.text.isEmpty(), qPrintable(guard.text));
    QVERIFY2(shown, qPrintable(previewText(panel)));
    QVERIFY2(finished, "the preview task must end");
    QVERIFY2(shownMs < 500,
             qPrintable(QStringLiteral("the 512 MiB member took %1 ms to preview, so it was read "
                                       "whole instead of its head")
                            .arg(shownMs)));
    QVERIFY2(stall < 600, qPrintable(QStringLiteral("the window thread stalled for %1 ms").arg(stall)));
    QVERIFY2(previewTempLeftovers().isEmpty(),
             qPrintable(previewTempLeftovers().join(QStringLiteral(", "))));

    // The archive is untouched and nothing was created beside it.
    QVERIFY(original.open(QIODevice::ReadOnly));
    QCOMPARE(QCryptographicHash::hash(original.readAll(), QCryptographicHash::Sha256), before);
    QCOMPARE(QDir(big.path()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden
                                        | QDir::System),
             QStringList{QStringLiteral("notes.tar.gz")});
    window.close();
}

// The same for a binary member: its preview is its name and kind, which the
// head gives too, so a 256 MiB member is never unpacked to be named.
void TestPreviewWindow::previewingALargeBinaryArchiveMemberReadsOnlyAHead()
{
    QTemporaryDir big(QStringLiteral("/dev/shm/listista-previewhead-XXXXXX"));
    if (!big.isValid())
        QSKIP("this machine has no /dev/shm to hold a large archive");
    const QString archive = QDir(big.path()).filePath(QStringLiteral("big.tar.bz2"));
    const qint64 memberBytes = 256LL * 1024 * 1024;
    QVERIFY2(writeZeroTarBz2(archive, QStringLiteral("big.bin"), memberBytes),
             "could not build the test archive");

    QSettings settings;
    settings.setValue(QStringLiteral("startup/source"), QUrl::fromLocalFile(big.path()).toString());
    settings.sync();

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    panel->setUri(VfsUri::archiveUriFor(QUrl::fromLocalFile(archive).toString()));
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 30000);
    const int row = rowOf(panel, QStringLiteral("big.bin"));
    QVERIFY2(row >= 0, "the archive's member must be listed");
    panel->view()->selectionModel()->clear();
    panel->view()->setCurrentIndex(QModelIndex());

    UnexpectedBoxGuard guard;
    WindowHeartbeat beat;
    QElapsedTimer command;
    beat.start();
    command.start();
    selectRow(panel, row);
    const bool shown = waitFor(
        [panel] {
            return !previewText(panel).contains(QStringLiteral("Loading"))
                && previewText(panel).contains(QStringLiteral("big.bin"));
        },
        120000);
    const qint64 shownMs = command.elapsed();
    const bool finished = waitFor([] { return operationDialogShown() == nullptr; }, 120000);
    const qint64 stall = beat.worstMs();
    const int ticks = beat.ticks();
    beat.stop();
    qInfo("archive kind head: the preview showed after %lld ms, longest window stall %lld ms "
          "over %d ticks",
          shownMs, stall, ticks);

    QVERIFY2(guard.text.isEmpty(), qPrintable(guard.text));
    QVERIFY2(shown, qPrintable(previewText(panel)));
    QVERIFY2(finished, "the preview task must end");
    QVERIFY2(shownMs < 500,
             qPrintable(QStringLiteral("the 256 MiB member took %1 ms to preview, so it was read "
                                       "whole instead of its head")
                            .arg(shownMs)));
    QVERIFY2(stall < 600, qPrintable(QStringLiteral("the window thread stalled for %1 ms").arg(stall)));
    QVERIFY2(previewTempLeftovers().isEmpty(),
             qPrintable(previewTempLeftovers().join(QStringLiteral(", "))));
    QVERIFY(QFileInfo(archive).exists());
    window.close();
}

// A large remote text file: the server hands out only the head the pane needs,
// so the whole file is never downloaded. The fake server counts every byte it
// served, which is the bound this case checks.
void TestPreviewWindow::previewingALargeRemoteTextFileReadsOnlyAHead()
{
    QTemporaryDir remote;
    QVERIFY(remote.isValid());
    const QString remoteSource = QDir(remote.path()).filePath(QStringLiteral("notes.txt"));
    QVERIFY(writeTextFile(remoteSource, 32LL * 1024 * 1024));
    // Every full fetch would take about a second and download all 32 MiB.
    auto backend = std::make_shared<SlowRemoteBackend>(remoteSource, 96, 10);
    Vfs::instance().addBackend(backend);

    QSettings settings;
    settings.setValue(QStringLiteral("startup/source"), QStringLiteral("sftp://testhost/big"));
    settings.sync();

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    const int row = rowOf(panel, QStringLiteral("notes.txt"));
    QVERIFY2(row >= 0, "the server's file must be listed");
    panel->view()->selectionModel()->clear();
    panel->view()->setCurrentIndex(QModelIndex());

    UnexpectedBoxGuard guard;
    WindowHeartbeat beat;
    QElapsedTimer command;
    beat.start();
    command.start();
    selectRow(panel, row);
    const bool shown = waitFor(
        [panel] {
            return previewText(panel).contains(QStringLiteral("first line of the long notes file"));
        },
        60000);
    const qint64 shownMs = command.elapsed();
    const bool finished = waitFor([] { return operationDialogShown() == nullptr; }, 60000);
    const qint64 stall = beat.worstMs();
    const int ticks = beat.ticks();
    beat.stop();
    const qint64 served = backend->bytesServed();
    qInfo("remote text head: the preview showed after %lld ms, the server gave %lld bytes, "
          "longest window stall %lld ms over %d ticks",
          shownMs, served, stall, ticks);

    QVERIFY2(guard.text.isEmpty(), qPrintable(guard.text));
    QVERIFY2(shown, qPrintable(previewText(panel)));
    QVERIFY2(finished, "the preview task must end");
    QVERIFY2(served <= 64 * 1024,
             qPrintable(QStringLiteral("the server gave %1 bytes for a 32 MiB file, so the "
                                       "whole file was downloaded")
                            .arg(served)));
    QVERIFY2(shownMs < 500,
             qPrintable(QStringLiteral("the preview took %1 ms").arg(shownMs)));
    QVERIFY2(stall < 600, qPrintable(QStringLiteral("the window thread stalled for %1 ms").arg(stall)));
    QVERIFY2(previewTempLeftovers().isEmpty(),
             qPrintable(previewTempLeftovers().join(QStringLiteral(", "))));
    window.close();
}

// The same for a large remote binary file: naming its kind from the head must
// not download the whole file either.
void TestPreviewWindow::previewingALargeRemoteBinaryFileReadsOnlyAHead()
{
    QTemporaryDir remote;
    QVERIFY(remote.isValid());
    const QString remoteSource = QDir(remote.path()).filePath(QStringLiteral("huge.bin"));
    QVERIFY(writeBinaryFile(remoteSource, 32 * 1024 * 1024));
    auto backend = std::make_shared<SlowRemoteBackend>(remoteSource, 96, 10);
    Vfs::instance().addBackend(backend);

    QSettings settings;
    settings.setValue(QStringLiteral("startup/source"), QStringLiteral("sftp://testhost/big"));
    settings.sync();

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    const int row = rowOf(panel, QStringLiteral("huge.bin"));
    QVERIFY2(row >= 0, "the server's file must be listed");
    panel->view()->selectionModel()->clear();
    panel->view()->setCurrentIndex(QModelIndex());

    UnexpectedBoxGuard guard;
    WindowHeartbeat beat;
    QElapsedTimer command;
    beat.start();
    command.start();
    selectRow(panel, row);
    const bool shown = waitFor(
        [panel] {
            return !previewText(panel).contains(QStringLiteral("Loading"))
                && previewText(panel).contains(QStringLiteral("huge.bin"));
        },
        60000);
    const qint64 shownMs = command.elapsed();
    const bool finished = waitFor([] { return operationDialogShown() == nullptr; }, 60000);
    const qint64 stall = beat.worstMs();
    const int ticks = beat.ticks();
    beat.stop();
    const qint64 served = backend->bytesServed();
    qInfo("remote kind head: the preview showed after %lld ms, the server gave %lld bytes, "
          "longest window stall %lld ms over %d ticks",
          shownMs, served, stall, ticks);

    QVERIFY2(guard.text.isEmpty(), qPrintable(guard.text));
    QVERIFY2(shown, qPrintable(previewText(panel)));
    QVERIFY2(finished, "the preview task must end");
    QVERIFY2(served <= 64 * 1024,
             qPrintable(QStringLiteral("the server gave %1 bytes for a 32 MiB file, so the "
                                       "whole file was downloaded")
                            .arg(served)));
    QVERIFY2(shownMs < 500,
             qPrintable(QStringLiteral("the preview took %1 ms").arg(shownMs)));
    QVERIFY2(stall < 600, qPrintable(QStringLiteral("the window thread stalled for %1 ms").arg(stall)));
    QVERIFY2(previewTempLeftovers().isEmpty(),
             qPrintable(previewTempLeftovers().join(QStringLiteral(", "))));
    window.close();
}

// Cancelling a slow head read stops inside the head: the server is not asked
// for more than the head, no temp file is left, and the pane says so.
void TestPreviewWindow::cancellingASlowRemoteHeadReadLeavesNoTempFile()
{
    QTemporaryDir remote;
    QVERIFY(remote.isValid());
    const QString remoteSource = QDir(remote.path()).filePath(QStringLiteral("notes.txt"));
    QVERIFY(writeTextFile(remoteSource, 8LL * 1024 * 1024));
    // The head of 64 KiB is read in 8 steps with 40 ms after each, so the
    // cancel lands inside the head read.
    auto backend = std::make_shared<SlowRemoteBackend>(remoteSource, 96, 10, 8, 40);
    Vfs::instance().addBackend(backend);

    QSettings settings;
    settings.setValue(QStringLiteral("startup/source"), QStringLiteral("sftp://testhost/big"));
    settings.sync();

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    const int row = rowOf(panel, QStringLiteral("notes.txt"));
    QVERIFY2(row >= 0, "the server's file must be listed");
    panel->view()->selectionModel()->clear();
    panel->view()->setCurrentIndex(QModelIndex());

    UnexpectedBoxGuard guard;
    selectRow(panel, row);
    QPointer<OperationDialog> dialog = operationDialogShown();
    QVERIFY2(dialog, "the head read must show the progress window it can be stopped from");

    QElapsedTimer headStart;
    headStart.start();
    while (headStart.elapsed() < 60)
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    QVERIFY2(dialog && dialog->isVisible(),
             "the head read finished before the cancel could land on it");
    QElapsedTimer cancelClock;
    cancelClock.start();
    QMetaObject::invokeMethod(dialog.data(), "cancelRequested", Qt::DirectConnection);
    const bool stopped = waitFor([] { return operationDialogShown() == nullptr; }, 5000);
    const qint64 cancelMs = cancelClock.elapsed();
    const bool cancelledShown
        = waitFor([panel] { return previewText(panel).contains(QStringLiteral("Preview cancelled")); },
                  5000);
    const qint64 served = backend->bytesServed();
    qInfo("cancel remote head: the read stopped in %lld ms after the server gave %lld bytes", cancelMs,
          served);

    QVERIFY2(guard.text.isEmpty(), qPrintable(guard.text));
    QVERIFY2(stopped, "the head read must stop when it is cancelled");
    QVERIFY2(cancelMs < 600,
             qPrintable(QStringLiteral("cancel took %1 ms").arg(cancelMs)));
    QVERIFY2(cancelledShown, qPrintable(previewText(panel)));
    QVERIFY2(served <= 64 * 1024,
             qPrintable(QStringLiteral("the server gave %1 bytes before the read stopped, so "
                                       "more than the head was asked for")
                            .arg(served)));
    QVERIFY2(previewTempLeftovers().isEmpty(),
             qPrintable(previewTempLeftovers().join(QStringLiteral(", "))));
    window.close();
}

// A real picture inside an archive is still read whole, decoded at the pane's
// size off the window thread, and shown.
void TestPreviewWindow::previewingAnImageInsideAnArchiveStillDecodesIt()
{
    QTemporaryDir folder;
    QVERIFY(folder.isValid());
    const QString jpeg = QDir(folder.path()).filePath(QStringLiteral("photo.jpg"));
    QVERIFY(writeNoiseJpeg(jpeg, 700, 500));
    QVERIFY2(QFileInfo(jpeg).size() > 128 * 1024,
             "the picture must be larger than the head a preview reads");
    const QString archive = QDir(folder.path()).filePath(QStringLiteral("photos.tar.bz2"));
    QVERIFY(writeTarBz2FromFile(archive, QStringLiteral("photo.jpg"), jpeg));
    QVERIFY(QFile::remove(jpeg));

    QSettings settings;
    settings.setValue(QStringLiteral("startup/source"), QUrl::fromLocalFile(folder.path()).toString());
    settings.sync();

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    panel->setUri(VfsUri::archiveUriFor(QUrl::fromLocalFile(archive).toString()));
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    const int row = rowOf(panel, QStringLiteral("photo.jpg"));
    QVERIFY2(row >= 0, "the picture must be listed inside the archive");
    panel->view()->selectionModel()->clear();
    panel->view()->setCurrentIndex(QModelIndex());
    QLabel *pane = previewOf(panel);
    QVERIFY(pane);

    UnexpectedBoxGuard guard;
    WindowHeartbeat beat;
    beat.start();
    selectRow(panel, row);
    const bool decoded = waitFor([pane] { return !pane->pixmap().isNull(); }, 60000);
    const bool finished = waitFor([] { return operationDialogShown() == nullptr; }, 60000);
    const qint64 stall = beat.worstMs();
    const int ticks = beat.ticks();
    beat.stop();
    qInfo("archive image: longest window stall %lld ms over %d ticks", stall, ticks);

    QVERIFY2(guard.text.isEmpty(), qPrintable(guard.text));
    QVERIFY2(decoded, "a picture inside an archive must still be decoded for the pane");
    QVERIFY2(finished, "the preview task must end");
    QVERIFY2(previewText(panel).isEmpty(), qPrintable(previewText(panel)));
    QVERIFY2(stall < 600, qPrintable(QStringLiteral("the window thread stalled for %1 ms").arg(stall)));
    QVERIFY2(previewTempLeftovers().isEmpty(),
             qPrintable(previewTempLeftovers().join(QStringLiteral(", "))));
    QVERIFY(QFileInfo(archive).exists());
    window.close();
}

// A picture on a server is downloaded whole (it cannot be decoded from a head),
// and then decoded at the pane's size off the window thread.
void TestPreviewWindow::previewingARemoteImageStillDecodesIt()
{
    QTemporaryDir remote;
    QVERIFY(remote.isValid());
    const QString remoteSource = QDir(remote.path()).filePath(QStringLiteral("photo.jpg"));
    QVERIFY(writeNoiseJpeg(remoteSource, 700, 500));
    const qint64 pictureBytes = QFileInfo(remoteSource).size();
    QVERIFY2(pictureBytes > 128 * 1024,
             "the picture must be larger than the head a preview reads");
    // 8 steps with 10 ms after each: a short download the progress window shows.
    auto backend = std::make_shared<SlowRemoteBackend>(remoteSource, 8, 10);
    Vfs::instance().addBackend(backend);

    QSettings settings;
    settings.setValue(QStringLiteral("startup/source"), QStringLiteral("sftp://testhost/big"));
    settings.sync();

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 1, 10000);
    const int row = rowOf(panel, QStringLiteral("photo.jpg"));
    QVERIFY2(row >= 0, "the server's picture must be listed");
    panel->view()->selectionModel()->clear();
    panel->view()->setCurrentIndex(QModelIndex());
    QLabel *pane = previewOf(panel);
    QVERIFY(pane);

    UnexpectedBoxGuard guard;
    WindowHeartbeat beat;
    beat.start();
    selectRow(panel, row);
    const bool decoded = waitFor([pane] { return !pane->pixmap().isNull(); }, 60000);
    const bool finished = waitFor([] { return operationDialogShown() == nullptr; }, 60000);
    const qint64 stall = beat.worstMs();
    const int ticks = beat.ticks();
    beat.stop();
    const qint64 served = backend->bytesServed();
    qInfo("remote image: the server gave %lld bytes of a %lld-byte picture, longest window stall "
          "%lld ms over %d ticks",
          served, pictureBytes, stall, ticks);

    QVERIFY2(guard.text.isEmpty(), qPrintable(guard.text));
    QVERIFY2(decoded, "a picture on a server must still be decoded for the pane");
    QVERIFY2(finished, "the preview task must end");
    QVERIFY2(previewText(panel).isEmpty(), qPrintable(previewText(panel)));
    QVERIFY2(served >= pictureBytes,
             qPrintable(QStringLiteral("the server gave %1 bytes of a %2-byte picture")
                            .arg(served)
                            .arg(pictureBytes)));
    QVERIFY2(served <= pictureBytes + 64 * 1024,
             qPrintable(QStringLiteral("the server gave %1 bytes for a %2-byte picture")
                            .arg(served)
                            .arg(pictureBytes)));
    QVERIFY2(stall < 600, qPrintable(QStringLiteral("the window thread stalled for %1 ms").arg(stall)));
    QVERIFY2(previewTempLeftovers().isEmpty(),
             qPrintable(previewTempLeftovers().join(QStringLiteral(", "))));
    window.close();
}

// A picture of 80 megapixels needs 320 MB as RGB32, well over Qt's default
// image allocation limit of 128 MB; the reader used to refuse it, so the pane
// showed only the name and kind. The preview raises the limit and still
// decodes off the window thread at the pane's size.
void TestPreviewWindow::previewingAn80MegapixelPngAndBmpDecodesThem()
{
    const QSize pictureSize(10000, 8000);
    const QString pngPath = QDir(sourcePath()).filePath(QStringLiteral("large.png"));
    const QString bmpPath = QDir(sourcePath()).filePath(QStringLiteral("large.bmp"));
    {
        QImage picture(pictureSize, QImage::Format_RGB32);
        QVERIFY(!picture.isNull());
        picture.fill(QColor(30, 90, 160));
        QPainter painter(&picture);
        painter.setBrush(QColor(220, 180, 40));
        painter.setPen(Qt::NoPen);
        painter.drawEllipse(QPoint(5000, 4000), 3000, 2000);
        painter.end();
        QVERIFY(picture.save(pngPath, "PNG"));
        QVERIFY(picture.save(bmpPath, "BMP"));
    }

    MainWindow window{QString()};
    Panel *panel = window.sourcePanel();
    QTRY_COMPARE_WITH_TIMEOUT(panel->model()->rowCount(), 2, 10000);
    panel->view()->selectionModel()->clear();
    panel->view()->setCurrentIndex(QModelIndex());
    QLabel *pane = previewOf(panel);
    QVERIFY(pane);

    UnexpectedBoxGuard guard;
    WindowHeartbeat beat;
    beat.start();
    for (const QString &name : {QStringLiteral("large.png"), QStringLiteral("large.bmp")}) {
        const int row = rowOf(panel, name);
        QVERIFY2(row >= 0, "the picture must be listed");
        QElapsedTimer command;
        command.start();
        selectRow(panel, row);
        const qint64 commandMs = command.elapsed();
        const bool loadingAtReturn = previewText(panel).contains(QStringLiteral("Loading"));
        const bool settled = waitFor(
            [panel, pane] {
                return !pane->pixmap().isNull()
                    || (!previewText(panel).contains(QStringLiteral("Loading"))
                        && !previewText(panel).isEmpty());
            },
            120000);
        qInfo("%s preview: moving onto the picture returned in %lld ms",
              qPrintable(name), commandMs);

        QVERIFY2(guard.text.isEmpty(), qPrintable(guard.text));
        QVERIFY2(settled, "the preview must finish");
        QVERIFY2(!pane->pixmap().isNull(),
                 qPrintable(QStringLiteral("%1 showed \"%2\" instead of the picture")
                                .arg(name, previewText(panel))));
        QVERIFY2(loadingAtReturn, "the pane must say it is loading while the picture is decoded");
        // Decoded at the pane's size, not stored whole and shrunk on the
        // window thread.
        QVERIFY2(pane->pixmap().width() <= pane->width() + 2
                     && pane->pixmap().height() <= pane->height() + 2,
                 qPrintable(QStringLiteral("the preview is %1x%2 in a %3x%4 pane")
                                .arg(pane->pixmap().width())
                                .arg(pane->pixmap().height())
                                .arg(pane->width())
                                .arg(pane->height())));
        QVERIFY2(previewText(panel).isEmpty(), qPrintable(previewText(panel)));
        QVERIFY2(commandMs < 500,
                 qPrintable(QStringLiteral("moving onto the picture blocked the window for %1 ms")
                                .arg(commandMs)));
    }
    const qint64 stall = beat.worstMs();
    const int ticks = beat.ticks();
    beat.stop();
    qInfo("80 MP png/bmp preview: longest window stall %lld ms over %d ticks", stall, ticks);

    QVERIFY2(stall < 600, qPrintable(QStringLiteral("the window thread stalled for %1 ms").arg(stall)));
    QVERIFY2(operationDialogShown() == nullptr,
             "decoding a picture of the local folder needs no progress window");
    window.close();
}

QTEST_MAIN(TestPreviewWindow)
#include "test_previewwindow.moc"
