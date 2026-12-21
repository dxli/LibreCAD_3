#include "geospline.h"
#include <tinysplinecxx.cxx>
#include <cad/logger/logger.h>
#include <cmath>

using namespace lc;
using namespace geo;

const std::vector<Coordinate> &Spline::controlPoints() const {
    return _controlPoints;
}

bool Spline::closed() const {
    return _closed;
}

short Spline::degree() const {
    return _degree;
}

const std::vector<double> &Spline::knotPoints() const {
    return _knotPoints;
}

const std::vector<Coordinate> &Spline::fitPoints() const {
    return _fitPoints;
}


double Spline::startTanX() const {
    return _sTanX;
}

double Spline::startTanY() const {
    return _sTanY;
}

double Spline::startTanZ() const {
    return _sTanZ;

}

double Spline::endTanX() const {
    return _eTanX;
}

double Spline::endTanY() const {
    return _eTanY;
}

double Spline::endTanZ() const {
    return _eTanZ;
}

double Spline::nX() const {
    return _nX;
}
double Spline::nY() const {
    return _nY;
}
double Spline::nZ() const {
    return _nZ;
}
Spline::splineflag Spline::flags() const {
    return _flags;
}
double Spline::fitTolerance() const {
    return _fitTolerance;
}

Coordinate Spline::nearestPointOnPath(const Coordinate &coord) const {
    /// @todo implement
    /// @todo fix compiler warning
    return Coordinate(coord);//Force the intersection for now
}
Coordinate Spline::nearestPointOnEntity(const Coordinate &coord) const {
    /// @todo implement
    /// @todo fix compiler warning
    return Coordinate();
}

void Spline::populateCurve() {
    // TinySpline treats nearby knots as equal. Normalize the domain first and
    // reject distinct knots it cannot distinguish rather than changing the curve.
    _beziers.clear();
    if (degree()!=2 && degree()!=3) return;
    const auto order = std::size_t(degree()) + 1;
    if (_controlPoints.size()<order) return;
    try {
        auto splineCurve = tinyspline::BSpline(_controlPoints.size(), 3, degree(), tinyspline::BSpline::Type::Clamped);
        if (!_knotPoints.empty()) {
            const auto& knots = _knotPoints;
            if (knots.size()!=_controlPoints.size()+order ||
                !std::isfinite(knots.front()) || !std::isfinite(knots.back()) ||
                !(knots.back()>knots.front())) return;
            std::size_t multiplicity=0;
            for (std::size_t i=0;i<knots.size();++i) {
                if (!std::isfinite(knots[i]) || (i && knots[i]<knots[i-1]) ||
                    (i<order && knots[i]!=knots.front()) ||
                    (i>=knots.size()-order && knots[i]!=knots.back())) return;
                multiplicity=(!i || knots[i]!=knots[i-1]) ? 1 : multiplicity+1;
                if (multiplicity>order) return;
            }
            const double range=knots.back()-knots.front();
            if (!std::isfinite(range)) return;
            std::vector<tinyspline::real> normalized;
            normalized.reserve(knots.size());
            for (std::size_t i=0;i<knots.size();++i) {
                const auto value=(knots[i]-knots.front())/range;
                if (i && knots[i]!=knots[i-1] &&
                    (value-normalized.back()<TS_KNOT_EPSILON || value==normalized.back())) return;
                normalized.push_back(value);
            }
            splineCurve.setKnots(normalized);
        }
        std::vector<tinyspline::real> ts_controlPoints;
        for (const auto& cp : _controlPoints) {
            if (!std::isfinite(cp.x()) || !std::isfinite(cp.y()) || !std::isfinite(cp.z())) return;
            ts_controlPoints.push_back(cp.x());
            ts_controlPoints.push_back(cp.y());
            ts_controlPoints.push_back(cp.z());
        }
        splineCurve.setControlPoints(ts_controlPoints);
        auto beziers = splineCurve.toBeziers();

        const auto controlPoints = beziers.controlPoints();
        const auto stride = order*3;
        if (controlPoints.size()%stride) return;
        for (std::size_t i=0;i<controlPoints.size();i+=stride) {
            const auto point=[&](std::size_t j) {
                return Coordinate(controlPoints[i+3*j],controlPoints[i+3*j+1],controlPoints[i+3*j+2]);
            };
            if (degree()==2) _beziers.push_back(std::make_shared<Bezier>(point(0),point(1),point(2)));
            else _beziers.push_back(std::make_shared<CubicBezier>(point(0),point(1),point(2),point(3)));
        }
    } catch (const std::runtime_error& e) {
        _beziers.clear();
        LOG_ERROR << e.what() << std::endl;
    }
}

const std::vector<BB_CSPtr> Spline::beziers() const {
    return _beziers;
}

void Spline::trimAtPoint(const geo::Coordinate& c) {
    /// @todo implement
}
