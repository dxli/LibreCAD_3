#include "pathframe.h"
#include "pathantialias.h"
#include "pathgradient.h"
#include "pathfill.h"
#include "pathhatchtile.h"
#include "pathstroke.h"
#include "pathcoverage.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace lc { namespace viewer { namespace render {
namespace {
void check(bool ok, const char* code) {
    if (!ok) throw std::invalid_argument(code);
}

void validatePaint(const std::array<double,4>& rgba, double positionBound) {
    check(std::isfinite(positionBound) && positionBound >= 0 && positionBound <= .25,
          "invalid-position-bound");
    for (double channel : rgba)
        check(std::isfinite(channel) && channel >= 0 && channel <= 1, "invalid-color");
}
void validatePaint(const PaintState& state, double positionBound) {
    validatePaint(state.rgba, positionBound);
}

void validateAppendTarget(const Frame& frame) {
    check(frame.width && frame.height, "suspended-frame");
    check(frame.draws.size() < MaxFrameElements, "draw-limit");
}

Vertex pack(const Frame& frame, Point point, const std::array<double,4>& rgba,
            double positionBound, ColorEncoding encoding) {
    for (double channel : rgba)
        check(std::isfinite(channel) && channel >= 0 && channel <= 1, "invalid-gradient-stop");
    check(std::isfinite(point.x) && std::isfinite(point.y) &&
          std::abs(point.x) <= 1e8 && std::abs(point.y) <= 1e8, "precision-limit");

    const double scale = std::max({1., double(frame.width), double(frame.height),
                                   std::abs(point.x), std::abs(point.y)});
    const double reserve = std::nextafter(.125 + 64 * std::numeric_limits<float>::epsilon() * scale,
                                          std::numeric_limits<double>::infinity());
    check(reserve <= .25 - positionBound, "precision-limit");
    const double remaining = std::nextafter(.25 - positionBound - reserve, 0.);
    const float x = float(point.x), y = float(point.y);
    const double dx = std::abs(double(x) - point.x), dy = std::abs(double(y) - point.y);
    if (dx || dy) {
        const auto up = [](double value) {
            return std::nextafter(value, std::numeric_limits<double>::infinity());
        };
        const double error = up(up(dx * dx) + up(dy * dy));
        check(error <= std::nextafter(remaining * remaining, 0.), "precision-limit");
    }

    const float alpha = float(rgba[3]);
    const float factor = encoding == ColorEncoding::Premultiplied ? alpha : 1.f;
    return {x, y, float(rgba[0]) * factor, float(rgba[1]) * factor,
            float(rgba[2]) * factor, alpha};
}

void appendAnalyticLine(Frame& frame, const PreparedAnalyticLine& line) {
    validatePaint(line.rgba, 0);
    const double dx = line.end.x - line.start.x, dy = line.end.y - line.start.y;
    const double length = std::hypot(dx, dy);
    check(std::isfinite(length) && length > 0 && std::isfinite(line.radius) &&
          line.radius > 0 && line.radius <= 1e8,
          "invalid-analytic-line");
    check(frame.analyticLines.size() < MaxFrameElements &&
          frame.vertices.size() <= MaxFrameElements - frame.analyticLines.size() - 1, "vertex-limit");
    validateAppendTarget(frame);

    const float radius = float(line.radius);
    const double radiusError = std::abs(double(radius) - line.radius);
    check(std::isfinite(radius) && radius > 0, "precision-limit");
    const auto start = pack(frame, line.start, line.rgba, radiusError, ColorEncoding::Premultiplied);
    const auto end = pack(frame, line.end, line.rgba, radiusError, ColorEncoding::Premultiplied);
    check(start.x != end.x || start.y != end.y, "precision-limit");
    const AnalyticLine packed{start.x, start.y, end.x, end.y, radius, line.cap,
                              start.r, start.g, start.b, start.a};
    if (frame.draws.size() == frame.draws.capacity())
        frame.draws.reserve(std::min(MaxFrameElements, std::max<std::size_t>(1, frame.draws.size() * 2)));
    const std::size_t first = frame.analyticLines.size();
    frame.analyticLines.reserve(first + 1);
    frame.analyticLines.push_back(packed);
    frame.draws.push_back({first, 1, DrawSource::AnalyticLines, Coverage::Triangles,
                           ColorEncoding::Premultiplied, {}});
}

template<class Sample>
std::vector<CoverageBoundary> packBoundary(const Frame& frame, const PreparedCoverageBoundary& boundary,
                                           Sample&& sample, double positionBound) {
    check(boundary.edges.size() <= MaxFrameElements, "coverage-output-limit");
    std::size_t cornerCount = 0;
    double scale = std::max({1., double(frame.width), double(frame.height)});
    for (const auto& edge : boundary.edges) {
        cornerCount += edge.hasCorner;
        for (Point p : {edge.start, edge.end})
            scale = std::max({scale, std::abs(p.x), std::abs(p.y)});
    }
    check(cornerCount >= 3 && boundary.edges.size() >= 3 &&
          cornerCount <= MaxFrameElements - boundary.edges.size(), "invalid-coverage-boundary");
    const double normalBound = std::nextafter(32 * std::numeric_limits<float>::epsilon() * scale,
                                              std::numeric_limits<double>::infinity());
    const double packedBound = std::nextafter(positionBound + normalBound,
                                              std::numeric_limits<double>::infinity());
    check(packedBound <= .25, "precision-limit");
    auto packedNormal = [](Point p) {
        check(std::isfinite(p.x) && std::isfinite(p.y) && std::abs(p.x) <= 1 && std::abs(p.y) <= 1,
              "invalid-coverage-normal");
        return std::array<float,2>{{float(p.x), float(p.y)}};
    };
    auto unit = [](Point p) {
        const double length = std::hypot(p.x, p.y);
        check(std::isfinite(length) && length > 0, "invalid-coverage-tangent");
        return Point{p.x / length, p.y / length};
    };
    const auto writeColor = [](CoverageBoundary& record, const auto& field,
                               const Vertex& packed, Point source, bool edge) {
        const double dx = double(packed.x) - source.x, dy = double(packed.y) - source.y;
        std::array<float,4> rgba{};
        for (std::size_t i = 0; i < rgba.size(); ++i) {
            const double value = field.rgba[i] + field.dx[i] * dx + field.dy[i] * dy;
            check(std::isfinite(value) && std::isfinite(field.dx[i]) && std::isfinite(field.dy[i]) &&
                  std::abs(field.dx[i]) <= MaxCoverageColorSlope &&
                  std::abs(field.dy[i]) <= MaxCoverageColorSlope, "coverage-color-limit");
            rgba[i] = float(std::clamp(value, 0., 1.));
        }
        record.r = rgba[0]; record.g = rgba[1]; record.b = rgba[2]; record.a = rgba[3];
        if (edge) {
            record.drdx = float(field.dx[0]); record.dgdx = float(field.dx[1]);
            record.dbdx = float(field.dx[2]); record.dadx = float(field.dx[3]);
            record.drdy = float(field.dy[0]); record.dgdy = float(field.dy[1]);
            record.dbdy = float(field.dy[2]); record.dady = float(field.dy[3]);
        }
    };
    const auto continuous = [](const auto& a, const auto& b,
                               Point from, Point to) {
        for (std::size_t i = 0; i < a.rgba.size(); ++i) {
            const double expected = a.rgba[i] + a.dx[i] * (to.x - from.x) + a.dy[i] * (to.y - from.y);
            const double tolerance = 256 * std::numeric_limits<double>::epsilon() *
                std::max({1., std::abs(expected), std::abs(b.rgba[i])});
            check(std::isfinite(expected) && std::abs(expected - b.rgba[i]) <= tolerance,
                  "gradient-boundary-crosses-stop");
        }
    };

    std::vector<CoverageBoundary> result;
    result.reserve(cornerCount + boundary.edges.size());
    for (const auto& loop : boundary.loops) {
        check(loop.edgeCount >= 3 && loop.firstEdge <= boundary.edges.size() &&
              loop.edgeCount <= boundary.edges.size() - loop.firstEdge, "invalid-coverage-loop");
        for (std::size_t i = 0; i < loop.edgeCount; ++i) {
            const auto& edge = boundary.edges[loop.firstEdge + i];
            if (!edge.hasCorner) continue;
            const auto& next = boundary.edges[loop.firstEdge + (i + 1) % loop.edgeCount];
            const auto n0 = packedNormal(edge.outward), n1 = packedNormal(edge.endCorner.nextOutward);
            const auto t0 = packedNormal(unit({edge.start.x - edge.end.x, edge.start.y - edge.end.y}));
            const auto t1 = packedNormal(unit({next.end.x - next.start.x, next.end.y - next.start.y}));
            Point inward{-edge.outward.x - edge.endCorner.nextOutward.x,
                         -edge.outward.y - edge.endCorner.nextOutward.y};
            if (inward.x == 0 && inward.y == 0) inward = {-edge.outward.x, -edge.outward.y};
            const auto field = sample(edge.end, inward);
            const auto point = pack(frame, edge.end, field.rgba, packedBound, ColorEncoding::Straight);
            CoverageBoundary record;
            record.kind = CoverageBoundaryKind::Corner;
            record.ax = record.bx = point.x; record.ay = record.by = point.y;
            record.n0x = n0[0]; record.n0y = n0[1]; record.n1x = n1[0]; record.n1y = n1[1];
            record.t0x = t0[0]; record.t0y = t0[1]; record.t1x = t1[0]; record.t1y = t1[1];
            writeColor(record, field, point, edge.end, false);
            result.push_back(record);
        }
    }
    for (const auto& edge : boundary.edges) {
        const Point inward{-edge.outward.x, -edge.outward.y};
        const auto field = sample(edge.start, inward), endField = sample(edge.end, inward);
        continuous(field, endField, edge.start, edge.end);
        const auto a = pack(frame, edge.start, field.rgba, packedBound, ColorEncoding::Straight);
        const auto b = pack(frame, edge.end, endField.rgba, packedBound, ColorEncoding::Straight);
        const auto n = packedNormal(edge.outward);
        check(a.x != b.x || a.y != b.y, "precision-limit");
        CoverageBoundary record;
        record.kind = CoverageBoundaryKind::Edge;
        record.ax = a.x; record.ay = a.y; record.bx = b.x; record.by = b.y;
        record.n0x = n[0]; record.n0y = n[1];
        writeColor(record, field, a, edge.start, true);
        result.push_back(record);
    }
    return result;
}

void publish(Frame& frame, const std::vector<Vertex>& vertices,
             Coverage coverage, ColorEncoding encoding, std::size_t maskCount = 0,
             std::vector<CoverageBoundary> boundary = {}) {
    check(frame.analyticLines.size() <= MaxFrameElements - frame.vertices.size() &&
          frame.coverageBoundaries.size() <= MaxFrameElements - frame.vertices.size() - frame.analyticLines.size() &&
          vertices.size() <= MaxFrameElements - frame.vertices.size() - frame.analyticLines.size() -
                             frame.coverageBoundaries.size() &&
          boundary.size() <= MaxFrameElements - frame.vertices.size() - frame.analyticLines.size() -
                                     frame.coverageBoundaries.size() - vertices.size(), "vertex-limit");
    check(maskCount <= vertices.size() && maskCount % 3 == 0 &&
          (vertices.size() - maskCount) % 3 == 0, "invalid-hatch-mask");
    if (vertices.empty() || maskCount == vertices.size()) return;
    frame.vertices.reserve(frame.vertices.size() + vertices.size());
    frame.coverageBoundaries.reserve(frame.coverageBoundaries.size() + boundary.size());
    if (frame.draws.size() == frame.draws.capacity())
        frame.draws.reserve(std::min(MaxFrameElements, std::max<std::size_t>(1, frame.draws.size() * 2)));

    const auto first = frame.vertices.size();
    frame.vertices.insert(frame.vertices.end(), vertices.begin(), vertices.end());
    const auto boundaryFirst = frame.coverageBoundaries.size();
    frame.coverageBoundaries.insert(frame.coverageBoundaries.end(), boundary.begin(), boundary.end());
    DrawRange draw{first + maskCount, vertices.size() - maskCount, DrawSource::Vertices, coverage, encoding,
                   {maskCount ? first : 0, maskCount}};
    if (!boundary.empty())
        draw.boundary = {boundaryFirst, boundary.size()};
    frame.draws.push_back(draw);
}

void packTriangles(const Frame& frame, std::vector<Vertex>& vertices,
                   const std::vector<Triangle>& triangles, const std::array<double,4>& rgba,
                   double positionBound, ColorEncoding encoding) {
    for (const auto& triangle : triangles)
        for (const auto& point : triangle)
            vertices.push_back(pack(frame, point, rgba, positionBound, encoding));
}

void appendSolid(Frame& frame, const std::vector<Triangle>& triangles,
                 const PaintState& state, double positionBound,
                 std::vector<CoverageBoundary> boundary = {}) {
    validatePaint(state, positionBound);
    check(frame.analyticLines.size() <= MaxFrameElements - frame.vertices.size() &&
          frame.coverageBoundaries.size() <= MaxFrameElements - frame.vertices.size() - frame.analyticLines.size() &&
          triangles.size() <= (MaxFrameElements - frame.vertices.size() - frame.analyticLines.size() -
                               frame.coverageBoundaries.size()) / 3,
          "vertex-limit");
    if (triangles.empty()) return;
    check(!state.antialias || !boundary.empty(), "unsupported-frame-antialias");
    check(state.antialias || boundary.empty(), "unexpected-frame-boundary");
    validateAppendTarget(frame);

    std::vector<Vertex> vertices;
    vertices.reserve(triangles.size() * 3);
    packTriangles(frame, vertices, triangles, state.rgba, positionBound, ColorEncoding::Premultiplied);
    publish(frame, vertices, Coverage::Union, ColorEncoding::Premultiplied, 0, std::move(boundary));
}

void appendGradient(Frame& frame, const PreparedGradientFill& prepared) {
    const auto& fill = prepared.fill;
    validatePaint(fill.state, fill.positionBound);
    if (fill.triangles.empty()) return;
    validateAppendTarget(frame);

    check(frame.vertices.size() <= MaxFrameElements - frame.analyticLines.size() &&
          frame.coverageBoundaries.size() <= MaxFrameElements - frame.vertices.size() - frame.analyticLines.size(),
          "vertex-limit");
    const auto used = frame.vertices.size() + frame.analyticLines.size() + frame.coverageBoundaries.size();
    const auto available = MaxFrameElements - used;
    const auto mesh = prepareGradientMesh(prepared, {available, MaxFrameElements});
    const double bound = std::nextafter(fill.positionBound + mesh.positionBound,
                                        std::numeric_limits<double>::infinity());
    std::vector<Vertex> vertices;
    vertices.reserve(mesh.triangles.size() * 3);
    for (const auto& triangle : mesh.triangles)
        for (const auto& vertex : triangle)
            vertices.push_back(pack(frame, vertex.point, vertex.rgba, bound, ColorEncoding::Straight));
    std::vector<CoverageBoundary> boundary;
    if (fill.state.antialias) {
        const GradientSampler sampler(prepared.gradient);
        const auto& stops = sampler.gradient().stops;
        for (std::size_t i = 1; i < stops.size(); ++i)
            check(stops[i - 1].offset != stops[i].offset || stops[i - 1].rgba == stops[i].rgba,
                  "unsupported-gradient-antialias");
        std::vector<Triangle> triangles;
        triangles.reserve(mesh.triangles.size());
        for (const auto& triangle : mesh.triangles)
            triangles.push_back({{triangle[0].point, triangle[1].point, triangle[2].point}});
        CoverageLimits limits;
        limits.maxInputTriangles = std::min(limits.maxInputTriangles, triangles.size());
        limits.maxOutputElements = std::min(limits.maxOutputElements, available - vertices.size());
        const auto geometry = prepareCoverageBoundary(triangles, limits);
        const auto sample = [&](Point point, Point inward) { return sampler.sample(point, inward); };
        boundary = packBoundary(frame, geometry, sample, bound);
    }
    publish(frame, vertices, Coverage::PartitionedUnion, ColorEncoding::Straight, 0,
            std::move(boundary));
}

void appendHatch(Frame& frame, const PreparedTiledHatch& hatch) {
    const auto& mask = hatch.mask;
    const auto& ink = hatch.ink;
    const double bound = std::nextafter(std::max({hatch.positionBound, mask.positionBound,
        ink.positionBound}), std::numeric_limits<double>::infinity());
    validatePaint(mask.state, bound);
    validatePaint(ink.state, bound);
    check(ink.coverage == StrokeCoverage::UnionBeforeOver, "invalid-stroke-coverage");
    const auto available = MaxFrameElements - frame.vertices.size() - frame.analyticLines.size();
    check(mask.triangles.size() <= available / 3 &&
          ink.triangles.size() <= available / 3 - mask.triangles.size(), "vertex-limit");
    const std::size_t maskCount = mask.triangles.size() * 3, inkCount = ink.triangles.size() * 3;
    if (!maskCount || !inkCount) return;
    check(!mask.state.antialias && !ink.state.antialias, "unsupported-frame-antialias");
    validateAppendTarget(frame);

    std::vector<Vertex> vertices;
    vertices.reserve(maskCount + inkCount);
    const std::array<double, 4> transparent{};
    packTriangles(frame, vertices, mask.triangles, transparent, bound, ColorEncoding::Premultiplied);
    packTriangles(frame, vertices, ink.triangles, ink.state.rgba, bound, ColorEncoding::Premultiplied);
    publish(frame, vertices, Coverage::Union, ColorEncoding::Premultiplied, maskCount);
}
}

PreparedFrameBuilder::PreparedFrameBuilder(int width, int height, std::array<float,4> clear) {
    frame_.width = width;
    frame_.height = height;
    frame_.clear = clear;
    validateFrame(frame_);
}

void PreparedFrameBuilder::append(const PreparedStroke& stroke) {
    check(stroke.coverage == StrokeCoverage::UnionBeforeOver, "invalid-stroke-coverage");
    appendSolid(frame_, stroke.triangles, stroke.state, stroke.positionBound);
}

void PreparedFrameBuilder::append(const PreparedAnalyticLine& line) {
    appendAnalyticLine(frame_, line);
}

void PreparedFrameBuilder::append(const PreparedFill& fill) {
    if (!fill.state.antialias) {
        appendSolid(frame_, fill.triangles, fill.state, fill.positionBound);
        return;
    }
    CoverageLimits limits;
    const auto available = MaxFrameElements - frame_.vertices.size() - frame_.analyticLines.size() -
                           frame_.coverageBoundaries.size();
    check(fill.triangles.size() <= available / 3, "vertex-limit");
    limits.maxInputTriangles = std::min(limits.maxInputTriangles, available / 3);
    limits.maxOutputElements = std::min(limits.maxOutputElements, available - fill.triangles.size() * 3);
    const auto geometry = prepareCoverageBoundary(fill.triangles, limits);
    const auto sample = [&](Point, Point) {
        GradientFieldSample field;
        field.rgba = fill.state.rgba;
        return field;
    };
    appendSolid(frame_, fill.triangles, fill.state, fill.positionBound,
                packBoundary(frame_, geometry, sample, fill.positionBound));
}

void PreparedFrameBuilder::append(const PreparedGradientFill& fill) {
    appendGradient(frame_, fill);
}

void PreparedFrameBuilder::append(const PreparedTiledHatch& hatch) {
    appendHatch(frame_, hatch);
}

Frame PreparedFrameBuilder::finish() && {
    validateFrame(frame_);
    return std::move(frame_);
}
}}}
