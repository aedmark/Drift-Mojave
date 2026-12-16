#pragma once

#include "core/base/Expected.h"
#include "core/base/Time.h"

#include <QByteArray>
#include <QColor>
#include <QList>
#include <QString>

namespace drift {

class Project;

namespace interchange {

enum class MetadataScope {
    Auto,
    Bookmarks,
    Regions,
    Clips,
    All,
};

struct MetadataEntry
{
    QString type; // "chapter", "region", "clip"
    QString trackName;
    QString title;
    TimeUs startUs = 0;
    TimeUs endUs = 0;
    QString color;
    QString sourcePath;
};

MetadataScope metadataScopeFromString(const QString &scope);
QString metadataScopeToString(MetadataScope scope);

QList<MetadataEntry> collectMetadataEntries(const Project &project,
                                            MetadataScope scope = MetadataScope::Auto,
                                            bool chapterPreferred = false);

struct ChapterSpan
{
    int index = 0; // 1-based
    TimeUs startUs = 0;
    TimeUs endUs = 0;
    QString title;
    QColor color;
};

QList<ChapterSpan> chapterSpans(const Project &project, TimeUs rangeStartUs = 0, TimeUs rangeEndUs = -1);
QString formatYouTubeTimestamp(TimeUs us);
QString sanitizeChapterFilename(int index, int totalCount, const QString &title);

QByteArray exportToFcpxml(const Project &project);
QByteArray exportToEdl(const Project &project);
QByteArray exportToOtio(const Project &project);
QByteArray exportToVegasMarkersTsv(const Project &project);
QByteArray exportToChaptersTxt(const Project &project);
QByteArray exportToChaptersCsv(const Project &project);
QByteArray exportToChaptersJson(const Project &project);

QByteArray exportToCsv(const Project &project,
                       MetadataScope scope = MetadataScope::Auto,
                       QString *error = nullptr);
QByteArray exportToMetadataJson(const Project &project,
                                MetadataScope scope = MetadataScope::Auto,
                                QString *error = nullptr);
QByteArray exportToFfmetadata(const Project &project,
                              MetadataScope scope = MetadataScope::Auto,
                              QString *error = nullptr);
QByteArray exportToMatroskaXml(const Project &project,
                               MetadataScope scope = MetadataScope::Auto,
                               QString *error = nullptr);
QByteArray exportToOgmChapters(const Project &project,
                               MetadataScope scope = MetadataScope::Auto,
                               QString *error = nullptr);
QByteArray exportToYoutubeChaptersTxt(const Project &project,
                                      MetadataScope scope = MetadataScope::Auto,
                                      QString *error = nullptr);

// Dispatches `csv`, `json`, `ffmetadata`, `matroska_xml`, `ogm`, `youtube_txt`, or `vegas_tsv`.
QByteArray exportMetadataPayload(const Project &project, const QString &format,
                                 MetadataScope scope = MetadataScope::Auto,
                                 QString *error = nullptr);

// Writes a metadata export to disk. When `format` is empty, infers from `filePath` suffix
// (`.csv`, `.json`, `.ffmeta`, `.xml` -> Matroska XML, `.ogm`, `.tsv`, `.txt` -> YouTube TXT).
bool exportProjectMetadata(const Project &project, const QString &filePath,
                           const QString &format = QString(),
                           MetadataScope scope = MetadataScope::Auto,
                           QString *error = nullptr);

// Exports the project to `.fcpxml`, `.edl`, `.otio`, `.txt` (VEGAS TSV / `chapters_txt`),
// `.csv` (`csv` / `chapters_csv`), `.json` (`json` / `chapters_json`), or any metadata format.
// When `format` is empty, the format is inferred from `filePath`'s suffix.
[[nodiscard]] Expected<> exportProjectInterchange(const Project &project, const QString &filePath,
                                                  const QString &format = QString());

} // namespace interchange
} // namespace drift
