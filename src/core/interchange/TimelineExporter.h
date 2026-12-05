#pragma once

#include "core/base/Time.h"

#include <QByteArray>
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

QByteArray exportToFcpxml(const Project &project, QString *error = nullptr);
QByteArray exportToEdl(const Project &project, QString *error = nullptr);
QByteArray exportToOtio(const Project &project, QString *error = nullptr);
QByteArray exportToVegasMarkersTsv(const Project &project, QString *error = nullptr);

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

// Exports the project to `.fcpxml`, `.edl`, `.otio`, `.txt` (VEGAS TSV), or any metadata format.
// When `format` is empty, the format is inferred from `filePath`'s suffix.
bool exportProjectInterchange(const Project &project, const QString &filePath,
                              const QString &format = QString(), QString *error = nullptr);

} // namespace interchange
} // namespace drift
