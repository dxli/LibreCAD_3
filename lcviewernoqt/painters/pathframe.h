#pragma once
#include "renderframe.h"
#include "pathpoint.h"
#include <array>

namespace lc { namespace viewer { namespace render {
struct PreparedStroke;
struct PreparedAnalyticLine;
struct PreparedFill;
struct PreparedGradientFill;
struct PreparedTiledHatch;

// Packs ordered CPU-prepared draws into a pixel-space frame. Antialiased solid
// fills/strokes get shared-boundary coverage here; unsupported combinations
// fail. A failed append leaves earlier draws intact. finish() validates and
// transfers the frame. Cross-device position-error certification remains open.
class PreparedFrameBuilder {
public:
    PreparedFrameBuilder(int width, int height, std::array<float,4> clear = {{0,0,0,1}});
    void append(const PreparedStroke& stroke);
    void append(const PreparedStroke& stroke, const std::array<double,4>& rgba);
    void append(const PreparedAnalyticLine& line);
    void append(const PreparedFill& fill);
    void append(const PreparedFill& fill, const std::array<double,4>& rgba);
    void append(const PreparedGradientFill& fill);
    void append(const PreparedTiledHatch& hatch);
    void appendImage(std::shared_ptr<const ImagePixels> image, Point origin, Point u, Point v);
    Frame finish() &&;
private:
    Frame frame_;
};
}}}
