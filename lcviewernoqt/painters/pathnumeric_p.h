#pragma once
#include "pathpoint.h"
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace lc { namespace viewer { namespace render { namespace detail {
// Bounded error-free expansion for affine products and origin cancellation.
// No extended-precision assumption, heap allocation or per-consumer arithmetic.
struct Sum {
    explicit Sum(const char* diagnostic = "precision-limit") : diagnostic(diagnostic) {}
    std::array<double,64> a{};
    unsigned n = 0;
    const char* diagnostic;
    bool products = false;
    void check(bool ok) const { if (!ok) throw std::invalid_argument(diagnostic); }
    void add(double x) {
        check(std::isfinite(x)); unsigned m=0;
        for (unsigned i=0;i<n;++i) {
            const double v=a[i],s=x+v,b=s-x,r=(x-(s-b))+(v-b);
            check(std::isfinite(s));
            if (r) {check(m<a.size());a[m++]=r;} x=s;
        }
        if (x || !m) {check(m<a.size());a[m++]=x;} n=m;
    }
    void product(double x,double y) {
        const double p=x*y;
        check(std::isfinite(p));
        // Zero/sign/identity products are exact even for subnormal controls.
        if (!x || !y || std::abs(x)==1 || std::abs(y)==1) {add(p);return;}
        check(std::abs(p)>=std::numeric_limits<double>::min());products=true;
        add(std::fma(x,y,-p));add(p);
    }
    Sum scaled(double x) const {Sum out(diagnostic);for (unsigned i=0;i<n;++i) out.product(a[i],x);return out;}
    void append(const Sum& s) {for (unsigned i=0;i<s.n;++i) add(s.a[i]);products|=s.products;}
    double value() const {return n?a[n-1]:0;}
    double error() const {
        double e=products?std::numeric_limits<double>::denorm_min()*1048576:0;
        for (unsigned i=0;i+1<n;++i) e=std::nextafter(e+std::abs(a[i]),std::numeric_limits<double>::infinity());
        return e;
    }
};
inline std::array<double,2> difference(double a,double b) {
    const double x=a-b,z=x-a;
    return {{(a-(x-z))-(b+z),x}};
}
// Exact orientation for the bounded input-double domain. The fixed expansion
// avoids epsilon decisions and extended-precision assumptions.
inline int orient(Point a,Point b,Point c) {
    const auto x=difference(b.x,a.x),y=difference(b.y,a.y);
    const auto u=difference(c.x,a.x),v=difference(c.y,a.y);
    Sum e;
    for (unsigned i=0;i<2;++i) for (unsigned j=0;j<2;++j) {
        const double p=x[i]*v[j],q=y[i]*u[j];
        e.add(std::fma(x[i],v[j],-p));e.add(p);
        e.add(-std::fma(y[i],u[j],-q));e.add(-q);
    }
    return e.value()>0?1:(e.value()<0?-1:0);
}
}}}}
