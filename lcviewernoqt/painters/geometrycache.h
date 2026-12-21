#pragma once
#include "pathfill.h"
#include "pathstroke.h"
#include <cstdint>
#include <memory>
#include <string>
#include <variant>

namespace lc { namespace viewer { namespace render {
struct HatchTile;
// Private C++17 preparation API. Generations change on undo/reinsert and edits. Instance identifies
// the full insert path; style and view cover geometry policy and transform/DPI.
struct GeometryKey {
    std::uint64_t document = 0, entity = 0, generation = 0, instance = 0, style = 0, view = 0;
    bool operator==(const GeometryKey& other) const noexcept;
};

using CachedGeometry = std::variant<PreparedStroke, PreparedFill>;

// CPU geometry only. Owners may retain a result across eviction or invalidation.
// The caller applies live selection color when packing; it is not part of the key.
class GeometryCache {
public:
    explicit GeometryCache(std::size_t byteLimit, std::size_t entryLimit);
    ~GeometryCache();
    GeometryCache(const GeometryCache&) = delete;
    GeometryCache& operator=(const GeometryCache&) = delete;
    std::shared_ptr<const CachedGeometry> find(const GeometryKey& key);
    std::shared_ptr<const CachedGeometry> insert(GeometryKey key, CachedGeometry geometry);
    void invalidate(std::uint64_t document, std::uint64_t entity);
    void clear();
    std::size_t bytes() const noexcept;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Content keys include the complete transformed path and geometry policy.
// Color is applied at packing time, so selection changes cannot reuse stale ink.
// No document pointers or entity IDs are retained across edits or undo.
class PathGeometryCache {
public:
    struct Stats { std::size_t hits = 0, misses = 0, evictions = 0; };
    PathGeometryCache(std::size_t byteLimit, std::size_t entryLimit);
    ~PathGeometryCache();
    PathGeometryCache(const PathGeometryCache&) = delete;
    PathGeometryCache& operator=(const PathGeometryCache&) = delete;
    std::shared_ptr<const CachedGeometry> find(const PathCommand& command);
    std::shared_ptr<const CachedGeometry> insert(const PathCommand& command, CachedGeometry geometry);
    std::shared_ptr<const CachedGeometry> findHatch(const PathCommand& boundary, const HatchTile& tile,
                                                   double scale, double angle, std::size_t regionWork);
    std::shared_ptr<const CachedGeometry> insertHatch(const PathCommand& boundary, const HatchTile& tile,
        double scale, double angle, std::size_t regionWork, PreparedFill geometry);
    std::size_t bytes() const noexcept;
    Stats stats() const noexcept;
private:
    std::shared_ptr<const CachedGeometry> findKey(const std::string& key);
    std::shared_ptr<const CachedGeometry> insertKey(std::string key, CachedGeometry geometry);
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}}}
