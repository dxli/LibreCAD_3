#include "framepacking_p.h"
#include "pathcoverage.h"
#include "pathgradient.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace lc { namespace viewer { namespace render {
namespace {
void check(bool ok, const char* code) {
    if (!ok) throw std::invalid_argument(code);
}

template<class Sample>
std::vector<CoverageBoundary> packCoverageBoundary(int width, int height,
    const PreparedCoverageBoundary& boundary, Sample&& sample, double positionBound) {
    check(boundary.edges.size() <= MaxFrameElements, "coverage-output-limit");
    std::size_t cornerCount = 0;
    double scale = std::max({1., double(width), double(height)});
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
    const auto packedNormal = [](Point p) {
        check(std::isfinite(p.x) && std::isfinite(p.y) && std::abs(p.x) <= 1 && std::abs(p.y) <= 1,
              "invalid-coverage-normal");
        return std::array<float,2>{{float(p.x), float(p.y)}};
    };
    const auto unit = [](Point p) {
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
    const auto continuous = [](const auto& a, const auto& b, Point from, Point to) {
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
            const auto incoming = sample(edge.end, inward,
                unit({edge.start.x - edge.end.x, edge.start.y - edge.end.y}));
            const auto outgoing = sample(edge.end, inward,
                unit({next.end.x - next.start.x, next.end.y - next.start.y}));
            const auto field = sample(edge.end, inward, Point{});
            check(incoming.rgba == outgoing.rgba && outgoing.rgba == field.rgba,
                  "unsupported-gradient-corner-stop");
            const auto point = packVertex(width, height, edge.end, field.rgba, packedBound, ColorEncoding::Straight);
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
        const auto n = packedNormal(edge.outward);
        const Point tangent = unit({edge.end.x - edge.start.x, edge.end.y - edge.start.y});
        const auto field = sample(edge.start, inward, tangent);
        const auto endField = sample(edge.end, inward, {-tangent.x, -tangent.y});
        continuous(field, endField, edge.start, edge.end);
        const auto a = packVertex(width, height, edge.start, field.rgba, packedBound, ColorEncoding::Straight);
        const auto b = packVertex(width, height, edge.end, endField.rgba, packedBound, ColorEncoding::Straight);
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
}

Vertex packVertex(int width, int height, Point point, const std::array<double,4>& rgba,
                  double positionBound, ColorEncoding encoding) {
    for (double channel : rgba)
        check(std::isfinite(channel) && channel >= 0 && channel <= 1, "invalid-gradient-stop");
    check(std::isfinite(point.x) && std::isfinite(point.y) &&
          std::abs(point.x) <= 1e8 && std::abs(point.y) <= 1e8, "precision-limit");

    const double scale = std::max({1., double(width), double(height),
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

std::vector<CoverageBoundary> packCoverageBoundary(int width, int height,
    const PreparedCoverageBoundary& boundary, const std::array<double,4>& rgba, double positionBound) {
    const auto sample = [&](Point, Point, Point) {
        GradientFieldSample field;
        field.rgba = rgba;
        return field;
    };
    return packCoverageBoundary(width, height, boundary, sample, positionBound);
}

std::vector<CoverageBoundary> packCoverageBoundary(int width, int height,
    const PreparedCoverageBoundary& boundary, const GradientSampler& sampler, double positionBound) {
    const auto sample = [&](Point point, Point inward, Point tangent) {
        return sampler.sampleBoundary(point, inward, tangent);
    };
    return packCoverageBoundary(width, height, boundary, sample, positionBound);
}
}}}
