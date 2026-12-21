#include "geometrycache.h"
#include "pathhatchtile.h"
#include <algorithm>
#include <list>
#include <limits>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>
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

namespace {
// Keys are private to this process. Append fields individually to avoid padding
// and compare the complete bytes after hashing, including on hash collisions.
std::string pathKey(const PathCommand& c, std::size_t limit) {
    if (c.path.size() > limit / sizeof(PathElement) ||
        c.state.dash.size() > limit / sizeof(double)) return {};
    std::string key;
    const auto add = [&](const auto& value) {
        key.append(reinterpret_cast<const char*>(&value), sizeof(value));
    };
    const auto point = [&](Point p) { add(p.x); add(p.y); };
    add(c.operation); add(c.pointUnits); add(c.pointDiameter); add(c.inputPositionBound);
    const auto& s = c.state;
    add(s.lineWidth); add(s.lineWidthCompensation); add(s.dashOffset);
    add(s.dashScaled); add(s.antialias);
    const auto& t = s.transform;
    add(t.xx); add(t.xy); add(t.yx); add(t.yy); add(t.tx); add(t.ty); point(t.origin);
    add(s.dash.size());
    for (double d : s.dash) add(d);
    add(c.path.size());
    for (const auto& p : c.path) {
        add(p.verb); point(p.point); point(p.control1); point(p.control2); add(p.weight);
    }
    if (key.size() > limit / 2) return {}; // The index and LRU each own a key.
    return key;
}
}

struct PathGeometryCache::Impl {
    struct Entry {
        std::shared_ptr<const CachedGeometry> geometry;
        std::size_t bytes;
        std::list<std::string>::iterator position;
    };
    const std::size_t limit, countLimit;
    std::size_t used = 0;
    Stats stats;
    std::list<std::string> lru;
    std::unordered_map<std::string, Entry> entries;
    Impl(std::size_t bytes, std::size_t count) : limit(bytes), countLimit(count) {}
};

PathGeometryCache::PathGeometryCache(std::size_t bytes, std::size_t count)
    : impl_(new Impl(bytes, count)) {}
PathGeometryCache::~PathGeometryCache() = default;

std::shared_ptr<const CachedGeometry> PathGeometryCache::find(const PathCommand& command) {
    auto key=pathKey(command,impl_->limit);
    if (!key.empty()) key.insert(0,1,'P');
    return findKey(key);
}
std::shared_ptr<const CachedGeometry> PathGeometryCache::findKey(const std::string& key) {
    auto& c = *impl_;
    auto it = c.entries.find(key);
    if (it == c.entries.end()) { ++c.stats.misses; return {}; }
    ++c.stats.hits;
    c.lru.splice(c.lru.begin(), c.lru, it->second.position);
    return it->second.geometry;
}

std::shared_ptr<const CachedGeometry> PathGeometryCache::insert(const PathCommand& command, CachedGeometry geometry) {
    auto key=pathKey(command,impl_->limit);
    if (!key.empty()) key.insert(0,1,'P');
    return insertKey(std::move(key),std::move(geometry));
}
namespace {
std::string hatchKey(const PathCommand& boundary,const HatchTile& tile,double scale,double angle,
                     std::size_t regionWork,std::size_t limit) {
    auto key=pathKey(boundary,limit);
    if (key.empty() || boundary.state.rgba!=tile.state.rgba ||
        tile.commands.size()>limit/sizeof(PathCommand)) return {};
    auto add=[&](const auto& value) {key.append(reinterpret_cast<const char*>(&value),sizeof(value));};
    auto append=[&](const std::string& value) {
        if (value.empty() || value.size()>limit/2 || key.size()>limit/2-value.size()) return false;
        add(value.size());key+=value;return key.size()<=limit/2;
    };
    key.insert(0,1,'H');add(scale);add(angle);add(regionWork);
    add(tile.minimum.x);add(tile.minimum.y);add(tile.maximum.x);add(tile.maximum.y);
    add(tile.period.x);add(tile.period.y);add(tile.commands.size());
    PathCommand state;state.state=tile.state;
    if (!append(pathKey(state,limit))) return {};
    for (const auto& command:tile.commands)
        if (command.state.rgba!=tile.state.rgba || !append(pathKey(command,limit))) return {};
    return key.size()<=limit/2?key:std::string{};
}
}
std::shared_ptr<const CachedGeometry> PathGeometryCache::findHatch(const PathCommand& boundary,
        const HatchTile& tile,double scale,double angle,std::size_t regionWork) {
    return findKey(hatchKey(boundary,tile,scale,angle,regionWork,impl_->limit));
}
std::shared_ptr<const CachedGeometry> PathGeometryCache::insertHatch(const PathCommand& boundary,
        const HatchTile& tile,double scale,double angle,std::size_t regionWork,PreparedFill geometry) {
    return insertKey(hatchKey(boundary,tile,scale,angle,regionWork,impl_->limit),std::move(geometry));
}
std::shared_ptr<const CachedGeometry> PathGeometryCache::insertKey(std::string key, CachedGeometry geometry) {
    auto& c = *impl_;
    if (!c.countLimit || key.empty() || key.size()>c.limit/2)
        return std::make_shared<const CachedGeometry>(std::move(geometry));
    const auto keyBytes = key.size() * 2;
    std::size_t meshBytes;
    try { meshBytes = charge(geometry, c.limit - keyBytes); }
    catch (const std::invalid_argument&) {
        return std::make_shared<const CachedGeometry>(std::move(geometry)); // Transient.
    }
    const auto size = keyBytes + meshBytes;
    auto old = c.entries.find(key);
    if (old != c.entries.end()) {
        c.lru.splice(c.lru.begin(), c.lru, old->second.position);
        return old->second.geometry;
    }
    auto value = std::make_shared<const CachedGeometry>(std::move(geometry));
    // Publish both indexes before evicting. Allocation failure leaves them intact.
    c.lru.push_front(key);
    try { c.entries.emplace(std::move(key), Impl::Entry{value, size, c.lru.begin()}); }
    catch (...) { c.lru.pop_front(); throw; }
    while (c.entries.size() > c.countLimit || size > c.limit - c.used) {
        auto last = c.entries.find(c.lru.back());
        c.used -= last->second.bytes;
        c.entries.erase(last);
        c.lru.pop_back();
        ++c.stats.evictions;
    }
    c.used += size;
    return value;
}
std::size_t PathGeometryCache::bytes() const noexcept { return impl_->used; }
PathGeometryCache::Stats PathGeometryCache::stats() const noexcept { return impl_->stats; }
}}}
