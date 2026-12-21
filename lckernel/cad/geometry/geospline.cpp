#include "geospline.h"
#include <array>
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
    _beziers.clear();
    if (degree()!=2 && degree()!=3) return;
    const std::size_t p=degree(), n=_controlPoints.size(), order=p+1;
    if (n<order) return;
    for (const auto& c:_controlPoints)
        if (!std::isfinite(c.x()) || !std::isfinite(c.y()) || !std::isfinite(c.z())) return;

    std::vector<double> knots=_knotPoints;
    if (knots.empty()) {
        knots.resize(n+order);
        for (std::size_t i=0;i<knots.size();++i)
            knots[i]=i<=p ? 0 : i>=n ? 1 : double(i-p)/double(n-p);
    } else {
        if (knots.size()!=n+order || !std::isfinite(knots.front()) ||
            !std::isfinite(knots.back()) || !(knots.back()>knots.front())) return;
        std::size_t multiplicity=0;
        for (std::size_t i=0;i<knots.size();++i) {
            if (!std::isfinite(knots[i]) || (i && knots[i]<knots[i-1]) ||
                (i<order && knots[i]!=knots.front()) ||
                (i>=knots.size()-order && knots[i]!=knots.back())) return;
            multiplicity=(!i || knots[i]!=knots[i-1]) ? 1 : multiplicity+1;
            if (multiplicity>order) return;
        }
        const double range=knots.back()-knots.front(), start=knots.front();
        if (!std::isfinite(range)) return;
        double previous=-1, original=start;
        for (auto& knot:knots) {
            const double value=(knot-start)/range;
            if (knot!=original && !(value>previous)) return;
            original=knot;previous=value;knot=value;
        }
    }
    // Evaluate the B-spline blossom on each span to obtain its Bernstein
    // controls. The work per span is bounded by the supported degree.
    Coordinate previous;
    bool continuous=false;
    for (std::size_t k=p;k<n;++k) {
        const double a=knots[k], b=knots[k+1];
        if (!(b>a)) continue;
        std::array<Coordinate,4> controls;
        for (std::size_t j=0;j<=p;++j) {
            std::array<Coordinate,4> d;
            for (std::size_t i=0;i<=p;++i) d[i]=_controlPoints[k-p+i];
            for (std::size_t r=1;r<=p;++r) for (std::size_t i=p;i>=r;--i) {
                const auto index=k-p+i;
                const double u=r<=p-j ? a : b;
                const double t=(u-knots[index])/(knots[index+p-r+1]-knots[index]);
                d[i]=d[i-1]*(1-t)+d[i]*t;
            }
            controls[j]=d[p];
            if (!std::isfinite(controls[j].x()) || !std::isfinite(controls[j].y()) || !std::isfinite(controls[j].z())) {
                _beziers.clear();return;
            }
        }
        if (continuous) controls[0]=previous;
        previous=controls[p];
        // A full-order internal knot separates independent curve pieces.
        std::size_t next=k+1;
        while (next+1<knots.size() && knots[next+1]==b) ++next;
        continuous=next-(k+1)+1<order;
        if (p==2) _beziers.push_back(std::make_shared<Bezier>(controls[0],controls[1],controls[2]));
        else _beziers.push_back(std::make_shared<CubicBezier>(controls[0],controls[1],controls[2],controls[3]));
    }
}

const std::vector<BB_CSPtr> Spline::beziers() const {
    return _beziers;
}

void Spline::trimAtPoint(const geo::Coordinate& c) {
    /// @todo implement
}
