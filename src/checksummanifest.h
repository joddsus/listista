#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QtGlobal>

#include <functional>

// Interoperable checksum manifests: CRC-32 SFV files and GNU/BSD SHA-256
// files. This is the roadmap's "additional interoperable checksum format":
// a manifest written here can be checked with any SFV or sha256sum tool, and a
// manifest written elsewhere can be checked here. Kept free of widgets so
// creation, parsing and verification can be tested without a GUI, and
// verification never writes or repairs anything.
namespace ChecksumManifest {

enum class Format {
    Sfv,    // "<name> <CRC32>" lines, ';' comments
    Sha256, // GNU sha256sum "<digest>  <name>" lines
};

QString formatName(Format format);
// The file name suffix used for a new manifest (".sfv", ".sha256").
QString suffix(Format format);

// CRC-32 (IEEE 802.3, the zlib and MS-DOS polynomial 0xEDB88320).
quint32 crc32(const QByteArray &data);
// Incremental form, so a large file is hashed in bounded chunks.
quint32 crc32Update(quint32 previous, const QByteArray &data);

struct Entry {
    QString name;
    QString digest; // lowercase hex
    Format format = Format::Sfv;
};

struct BuildResult {
    QString text;
    // Items skipped because they were not regular files or could not be read.
    QStringList unreadable;
    int count = 0;
    bool cancelled = false;
};

// One manifest line per regular file, sorted by name. `files` are absolute
// local paths; only their base names are recorded, so the manifest is
// relative to the folder it is written in. Symlinks and folders are skipped.
BuildResult build(const QStringList &files, Format format,
                  const std::function<bool()> &cancelled = {});

// Parses one manifest line. Returns false for a blank line, a ';' or '#'
// comment, or a line in a format this build cannot check. A names that is
// absolute or contains a path separator is refused, so a hostile manifest
// cannot point outside its folder.
bool parseLine(const QString &line, Entry *entry);

enum class State { Match, Mismatch, Missing, Unreadable, Unsupported };

struct VerifyItem {
    State state = State::Unsupported;
    QString name;
    QString expected;
    QString actual; // digest, or the read error for Unreadable
};

struct VerifyResult {
    QVector<VerifyItem> items;
    QString error; // the manifest itself could not be used
    int matched = 0;
    int failed = 0;  // mismatch, missing or unreadable
    int skipped = 0; // non-comment lines this build does not check
    bool cancelled = false;
};

// Verifies every entry in `text` against `<directory>/<name>`. A name that is
// absolute or contains a path separator is Unsupported and is never opened.
VerifyResult verify(const QString &directory, const QString &text,
                    const std::function<bool()> &cancelled = {});

} // namespace ChecksumManifest
