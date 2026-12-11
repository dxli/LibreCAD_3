#include "pathdash.h"
#include <cmath>
#include <stdexcept>
#include <utility>

namespace lc { namespace viewer { namespace render {
namespace {
void check(bool ok, const char* code) { if (!ok) throw std::invalid_argument(code); }
}
DashPattern normalizeDash(const PaintState& state) {
    check(state.dash.size()<=1024 && std::isfinite(state.dashOffset),"invalid-dash");
    DashPattern result;result.values=state.dash;
    for (double v:state.dash) {check(std::isfinite(v) && v>=0,"invalid-dash");result.period+=v;}
    check(std::isfinite(result.period) && (state.dash.empty() || result.period>0),"invalid-dash");
    if (state.dash.size()%2) {result.values.insert(result.values.end(),state.dash.begin(),state.dash.end());result.period*=2;}
    check(std::isfinite(result.period),"invalid-dash");
    // Match legacy Cairo's public normalized state: a zero internal interval
    // merges its neighbors. Keep endpoint zeros; all-zero gaps mean solid.
    std::vector<double> canonical;
    for (double value:result.values) {
        if (canonical.size()>=2 && canonical.back()==0) {
            canonical[canonical.size()-2]+=value;canonical.pop_back();
        } else canonical.push_back(value);
    }
    bool gap=false;for (std::size_t i=1;i<canonical.size();i+=2) gap|=canonical[i]>0;
    result.values=std::move(canonical);
    if (!gap) {result.values.clear();result.period=0;}
    if (result.period) {result.phase=std::fmod(state.dashOffset,result.period);if (result.phase<0) result.phase+=result.period;}
    return result;
}
}}}
