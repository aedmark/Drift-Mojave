#pragma once

#include "engine/decode/probe/GopIndex.h"

#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QThreadPool>

#include <list>
#include <memory>

// Asynchronous demuxed GOP packet index cache for the scene-graph timeline, keyframe snapping,
// and keyframe navigation. Mirrors ClipThumbnailStore's bounded pool + LRU memory budget.
class GopIndexStore : public QObject
{
    Q_OBJECT

public:
    explicit GopIndexStore(QObject *parent = nullptr);
    ~GopIndexStore() override;

    static GopIndexStore &instance();

    // Returns the cached index immediately if ready; otherwise queues a background build
    // (checking the on-disk binary cache first) and emits indexReady(path) when done.
    std::shared_ptr<const drift::GopIndex> index(const QString &path);

    // Cache-only lookup; never triggers background work.
    std::shared_ptr<const drift::GopIndex> peek(const QString &path) const;

    // Returns the cached index or loads/builds it synchronously and caches the result.
    std::shared_ptr<const drift::GopIndex> ensureLoaded(const QString &path);

    // Drops cached entries and failures whose path starts with prefix.
    void forgetPrefix(const QString &prefix);
    void clear();

signals:
    void indexReady(const QString &path);

private:
    void finish(const QString &path, std::shared_ptr<const drift::GopIndex> built);
    void touch(const QString &path) const;
    void evict();

    struct Entry
    {
        std::shared_ptr<const drift::GopIndex> index;
        qint64 bytes = 0;
        std::list<QString>::iterator lru;
    };

    QHash<QString, Entry> m_entries;
    mutable std::list<QString> m_lru;
    QSet<QString> m_pending;
    QSet<QString> m_failed;
    qint64 m_bytes = 0;
    qint64 m_budget = 0;
    QThreadPool m_pool;
};
