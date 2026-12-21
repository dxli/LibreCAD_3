#pragma once
#include "lcpainter.h"
#include "cadpathpainter.h"
#include "regionpainter.h"
#include "pathframe.h"
#include "pathgradient.h"
#include "pathhatchtile.h"
#include "pathrecorder.h"
#include "rendersnapshot.h"
#include <cstddef>
#include <map>
#include <memory>
#include <functional>
#include <utility>

namespace lc { namespace viewer { namespace render {
class PathGeometryCache;
struct PathCacheStats { std::size_t hits = 0, misses = 0, evictions = 0; };
// Provisional CPU path adapter. Coordinates are target pixels after the current
// transform. Asset and readback operations require a host and fail explicitly.
class RecordingAdapter : public LcPainter, public RegionPainter, public CadPathPainter {
public:
    using ImageResolver = std::function<std::shared_ptr<const ImagePixels>(const std::string&)>;
    enum class Coordinates { Device, Cad };
    explicit RecordingAdapter(ImageResolver resolver = {}, Coordinates coordinates = Coordinates::Device,
                              RecordingLimits limits = {});
    ~RecordingAdapter() override;
    void create_resources() override {}
    void new_device_size(unsigned int width, unsigned int height) override;
    // Record in logical pixels; prepare in target pixels for the current display.
    Frame prepareFrame(double pixelRatio = 1) const;
    PathCacheStats geometryCacheStats() const;
    // Publish only a completed host readback. The pointer remains valid until
    // the next publication, size change or destruction.
    void acceptSnapshot(Snapshot snapshot);
    const Snapshot* completedSnapshot() const noexcept { return snapshot_.get(); }
    // Drop lookup handles when the document's asset directory changes.
    void clearImageCache();
    // Append an owned image in target coordinates without changing the path.
    void drawImage(std::shared_ptr<const ImagePixels> image, Point origin, Point u, Point v);
    const PathRecorder& recorder() const & { return recorder_; }
    const PathRecorder& recorder() const && = delete;

    void new_path() override { recorder_.newPath(); }
    void close_path() override { recorder_.closePath(); }
    void new_sub_path() override { recorder_.newSubPath(); }
    void clear(double r, double g, double b) override { clear(r,g,b,1); }
    void clear(double r, double g, double b, double a) override;
    void move_to(double x, double y) override { recorder_.moveTo(input({x,y})); }
    void line_to(double x, double y) override { recorder_.lineTo(input({x,y})); }
    void lineWidthCompensation(double v) override { recorder_.lineWidthCompensation(v); }
    void line_width(double v) override { recorder_.lineWidth(v); }
    double scale() override { return recorder_.state().transform.scale(); }
    void scale(double s) override { recorder_.scale(s); }
    void rotate(double r) override { recorder_.rotate(r); }
    void arc(double x,double y,double r,double s,double e) override { recorder_.arc(input({x,y}),r,cad()?-s:s,cad()?-e:e); }
    void arcNegative(double x,double y,double r,double s,double e) override { recorder_.arc(input({x,y}),r,cad()?-s:s,cad()?-e:e,true); }
    void circle(double x,double y,double r) override { recorder_.circle(input({x,y}),r); }
    void ellipse(double x,double y,double rx,double ry,double s,double e,double r=0) override {
        recorder_.ellipse(input({x,y}),rx,ry,cad()?-s:s,cad()?-e:e,cad()?-r:r,cad());
    }
    void rectangle(double x,double y,double w,double h) override { recorder_.rectangle(input({x,y}),w,cad()?-h:h); }
    void stroke() override;
    void source_rgb(double r,double g,double b) override { source_rgba(r,g,b,1); }
    void source_rgba(double r,double g,double b,double a) override;
    void translate(double x,double y) override { recorder_.translate(x,y); }
    void user_to_device(double* x,double* y) override;
    void device_to_user(double* x,double* y) override;
    void user_to_device_distance(double* x,double* y) override;
    void device_to_user_distance(double* x,double* y) override;
    void font_size(double,bool) override;
    void select_font_face(const char*,const char*) override;
    void text(const char*) override;
    TextExtends text_extends(const char*) override;
    void quadratic_curve_to(double a,double b,double x,double y) override { recorder_.quadraticTo(input({a,b}),input({x,y})); }
    void curve_to(double a,double b,double c,double d,double x,double y) override {
        recorder_.cubicTo(input({a,b}),input({c,d}),input({x,y}));
    }
    void save() override;
    void restore() override;
    long pattern_create_linear(double x,double y,double u,double v) override;
    void pattern_add_color_stop_rgba(long id,double offset,double r,double g,double b,double a) override;
    void set_pattern_source(long id) override;
    void pattern_destroy(long id) override;
    void fill() override;
    void fillRegion(const lc::geo::Region& region) override;
    void strokeCadPath(const std::shared_ptr<const lc::entity::CADEntity>& entity) override;
    bool hatchRegion(const lc::geo::Region& region, const lc::objects::Pattern& pattern,
                     double scale, double angle) override;
    void point(double x,double y,double size,bool device) override;
    void reset_transformations() override { recorder_.resetTransform(); }
    unsigned char* data() override;
    void set_dash(const double* values,int count,double offset,bool scaled) override;
    void dash_destroy() override { recorder_.dash({}); }
    long image_create(const std::string&) override;
    void image_destroy(long) override;
    void image(long,double,double,double,double,double,double) override;
    void disable_antialias() override { recorder_.antialias(false); }
    void enable_antialias() override { recorder_.antialias(true); }
    void getTranslate(double* x,double* y) override;
    bool isCachingEnabled() override { return false; }
    void startcaching() override;
    void finishcaching(unsigned long) override;
    LcPainter* getCacherpainter() override { return this; }
    bool isEntityCached(unsigned long) override { return false; }
    void renderEntityCached(unsigned long) override;
    void deleteEntityCached(unsigned long) override {}
    std::vector<std::string> getFontList() const override;
    void addFontsFromPath(const std::vector<std::string>&) override;
protected:
    Point input(Point p) const { if (cad()) p.y=-p.y; return p; }
private:
    bool cad() const noexcept { return coordinates_ == Coordinates::Cad; }
    PaintState regionState() const;
    void paint(bool fill);
    PathRecorder recorder_;
    std::unique_ptr<PathGeometryCache> geometryCache_;
    int width_ = 0, height_ = 0;
    std::unique_ptr<Snapshot> snapshot_;
    std::array<float,4> clear_{{0,0,0,1}};
    using GradientPtr = std::shared_ptr<LinearGradient>;
    std::map<long,GradientPtr> patterns_;
    GradientPtr source_;
    std::vector<std::shared_ptr<const LinearGradient>> sources_;
    struct HatchCommand { HatchTile tile; double scale, angle; std::size_t visited; };
    std::map<std::size_t,HatchCommand> hatches_;
    std::vector<GradientPtr> saved_;
    struct ImageCommand {
        std::size_t before;
        std::shared_ptr<const ImagePixels> image;
        Point origin, u, v;
    };
    ImageResolver imageResolver_;
    const Coordinates coordinates_;
    std::map<long,std::shared_ptr<const ImagePixels>> images_;
    std::map<std::string,long> imageNames_;
    std::size_t imageBytes_ = 0;
    std::vector<ImageCommand> imageCommands_;
    long nextImage_ = 0;
    long nextPattern_ = 0;
};
}}}
