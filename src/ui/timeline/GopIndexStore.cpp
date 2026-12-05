#include "ui/timeline/GopIndexStore.h"

#include <QPointer>
#include <QThread>

namespace {

#ifdef Q_OS_ANDROID
constexpr qint64 kGopBudgetBytes = 16ll * 1024 * 1024;
#else
constexpr qint64 kGopBudgetBytes = 64ll * 1024 * 1024;
#endif

} // namespace

GopIndexStore::GopIndexStore(QObject *parent)
    : QObject(parent)
    , m_budget(kGopBudgetBytes)
{
    m_pool.setMaxThreadCount(qBound(1, QThread::idealThreadCount() / 4, 2));
    m_pool.setThreadPriority(QThread::LowPriority);
}

GopIndexStore::~GopIndexStore()
{
    m_pool.clear();
    m_pool.waitForDone();
}

GopIndexStore &GopIndexStore::instance()
{
    static GopIndexStore store;
    return store;
}

std::shared_ptr<const drift::GopIndex> GopIndexStore::peek(const QString &path) const
{
    if (path.isEmpty())
        return {};
    const auto it = m_entries.constFind(path);
    if (it == m_entries.constEnd())
        return {};
    touch(path);
    return it->index;
}

std::shared_ptr<const drift::GopIndex> GopIndexStore::index(const QString &path)
{
    if (path.isEmpty() || m_failed.contains(path))
        return {};
    if (auto existing = peek(path))
        return existing;
    if (m_pending.contains(path))
        return {};

    m_pending.insert(path);
    QPointer<GopIndexStore> self(this);
    m_pool.start([self, path] {
        auto built = std::make_shared<drift::GopIndex>(drift::loadOrBuildGopIndex(path));
        if (!self)
            return;
        QMetaObject::invokeMethod(
            self.data(),
            [self, path, built]() {
                if (self)
                    self->finish(path, built);
            },
            Qt::QueuedConnection);
    });
    return {};
}

std::shared_ptr<const drift::GopIndex> GopIndexStore::ensureLoaded(const QString &path)
{
    if (path.isEmpty())
        return {};
    if (auto existing = peek(path))
        return existing;
    m_failed.remove(path);
    auto built = std::make_shared<drift::GopIndex>(drift::loadOrBuildGopIndex(path));
    finish(path, built);
    if (!built || !built->ok)
        return {};
    return built;
}

void GopIndexStore::finish(const QString &path, std::shared_ptr<const drift::GopIndex> built)
{
    m_pending.remove(path);
    if (!built || !built->ok || built->frames.isEmpty()) {
        m_failed.insert(path);
        return;
    }
    if (const auto existing = m_entries.find(path); existing != m_entries.end()) {
        m_bytes -= existing->bytes;
        m_lru.erase(existing->lru);
        m_entries.erase(existing);
    }
    const qint64 bytes = built->estimatedMemoryBytes();
    m_lru.push_front(path);
    m_entries.insert(path, Entry{built, bytes, m_lru.begin()});
    m_bytes += bytes;
    evict();
    emit indexReady(path);
}

void GopIndexStore::touch(const QString &path) const
{
    const auto it = m_entries.constFind(path);
    if (it == m_entries.constEnd())
        return;
    m_lru.splice(m_lru.begin(), m_lru, it->lru);
}

void GopIndexStore::forgetPrefix(const QString &prefix)
{
    for (auto it = m_entries.begin(); it != m_entries.end();) {
        if (!it.key().startsWith(prefix)) {
            ++it;
            continue;
        }
        m_bytes -= it->bytes;
        m_lru.erase(it->lru);
        it = m_entries.erase(it);
    }
    for (auto it = m_failed.begin(); it != m_failed.end();) {
        if (it->startsWith(prefix))
            it = m_failed.erase(it);
        else
            ++it;
    }
}

void GopIndexStore::clear()
{
    m_entries.clear();
    m_lru.clear();
    m_failed.clear();
    m_bytes = 0;
}

void GopIndexStore::evict()
{
    while (m_bytes > m_budget && m_lru.size() > 1) {
        const QString oldest = m_lru.back();
        m_lru.pop_back();
        const auto it = m_entries.find(oldest);
        if (it != m_entries.end()) {
            m_bytes -= it->bytes;
            m_entries.erase(it);
        }
    }
}

#include "moc_GopIndexStore.cpp"
