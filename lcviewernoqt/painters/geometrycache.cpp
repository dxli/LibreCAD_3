#include "geometrycache.h"
#include <algorithm>
#include <list>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace lc { namespace viewer { namespace render {
bool GeometryKey::operator==(const GeometryKey& b) const noexcept {
    return document == b.document && entity == b.entity && generation == b.generation &&
           instance == b.instance && style == b.style && view == b.view;
}

namespace {
// Charge owned vector capacity; fixed entry overhead is bounded by entryLimit.
std::size_t charge(const CachedGeometry& geometry, std::size_t limit) {
    std::size_t bytes = 0;
    auto add = [&](std::size_t count, std::size_t size) {
        if (count > (limit - bytes) / size) throw std::invalid_argument("cache-budget-limit");
        bytes += count * size;
    };
    std::visit([&](const auto& mesh) {
        add(mesh.triangles.capacity(), sizeof(Triangle));
        add(mesh.state.dash.capacity(), sizeof(double));
    }, geometry);
    return bytes;
}
}

struct GeometryCache::Impl {
    struct Entry { GeometryKey key; std::shared_ptr<const CachedGeometry> geometry; std::size_t bytes; };
    std::list<Entry> entries; // most recently used first
    std::size_t limit, countLimit, used = 0;
    Impl(std::size_t bytes, std::size_t count) : limit(bytes), countLimit(count) {}
};
GeometryCache::GeometryCache(std::size_t bytes, std::size_t count)
    : impl_(new Impl(bytes, count)) {}
GeometryCache::~GeometryCache() = default;

std::shared_ptr<const CachedGeometry> GeometryCache::find(const GeometryKey& key) {
    auto& entries = impl_->entries;
    auto it = std::find_if(entries.begin(), entries.end(), [&](const auto& e) { return e.key == key; });
    if (it == entries.end()) return {};
    entries.splice(entries.begin(), entries, it);
    return entries.front().geometry;
}

std::shared_ptr<const CachedGeometry> GeometryCache::insert(GeometryKey key, CachedGeometry geometry) {
    auto& c = *impl_;
    if (!c.countLimit) throw std::invalid_argument("cache-budget-limit");
    const auto size = charge(geometry, c.limit);
    auto value = std::make_shared<const CachedGeometry>(std::move(geometry));
    // Allocate before changing the cache, so allocation failure leaves it intact.
    std::list<Impl::Entry> pending;
    pending.push_front({key, value, size});
    auto old = std::find_if(c.entries.begin(), c.entries.end(), [&](const auto& e) { return e.key == key; });
    if (old != c.entries.end()) { c.used -= old->bytes; c.entries.erase(old); }
    while (c.entries.size() >= c.countLimit || size > c.limit - c.used) {
        c.used -= c.entries.back().bytes;
        c.entries.pop_back();
    }
    c.entries.splice(c.entries.begin(), pending);
    c.used += size;
    return value;
}

void GeometryCache::invalidate(std::uint64_t document, std::uint64_t entity) {
    auto& c = *impl_;
    for (auto it = c.entries.begin(); it != c.entries.end();) {
        if (it->key.document == document && it->key.entity == entity) {
            c.used -= it->bytes;
            it = c.entries.erase(it);
        } else ++it;
    }
}
void GeometryCache::clear() { impl_->entries.clear(); impl_->used = 0; }
std::size_t GeometryCache::bytes() const noexcept { return impl_->used; }
}}}
