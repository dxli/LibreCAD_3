#include "nativefixture.h"
#include <QBuffer>
#include "imageasset_p.h"
#include "imagecache_p.h"
#include "painters/recordingadapter.h"
#include "painters/pathframe.h"
#include <type_traits>
#include <utility>
#include <vector>

static_assert(!std::is_copy_constructible<lc::rhi::detail::ImageCache::Batch>::value &&
              std::is_move_constructible<lc::rhi::detail::ImageCache::Batch>::value,
              "Image upload batches must transfer ownership");
static_assert(!std::is_copy_constructible<lc::rhi::detail::ImageCache::Retained>::value &&
              std::is_move_constructible<lc::rhi::detail::ImageCache::Retained>::value,
              "Retained image pins must transfer ownership");
static_assert(!std::is_copy_constructible<lc::rhi::detail::ImageCache>::value,
              "Device-local image caches must have one owner");
static_assert(std::is_same<decltype(std::declval<const lc::rhi::detail::ImageCache::Batch&>().bindings()),
                           const std::vector<QRhiShaderResourceBindings*>&>::value,
              "Image bindings must be borrowed from the live batch");

namespace {
using namespace lc::rhi::test;
using namespace lc::rhi::detail;
using namespace lc::viewer::render;
class RenderImageTest : public RenderBuildTest {};

QByteArray payload(const QJsonValue& value) {
    const auto encoded=value.toString().toLatin1();
    const auto bytes=QByteArray::fromBase64(encoded,QByteArray::AbortOnBase64DecodingErrors);
    check(!bytes.isEmpty(),"Invalid image fixture");
    return bytes;
}
ImageAsset asset(const FixtureCase& c) {
    return decodeImage(payload(c.input("png-base64","text","none")));
}
QJsonArray corners(const ImageAsset& a,const FixtureCase& c) {
    const auto size=c.input("size","integers","physical-pixel").toArray();
    check(size==QJsonArray({a.width,a.height}),"Unexpected image dimensions");
    const auto basis=c.input("uv-basis","points2","model").toArray();
    const auto origin=c.input("insertion","vec2","model").toArray();
    check(basis.size()==2 && origin.size()==2,"Invalid image placement");
    const auto u=basis[0].toArray(), v=basis[1].toArray();
    check(u.size()==2 && v.size()==2,"Invalid image axes");
    const auto points=imageCorners(a,{{origin[0].toDouble(),origin[1].toDouble()},
        {u[0].toDouble()*a.width,u[1].toDouble()*a.width},
        {v[0].toDouble()*a.height,v[1].toDouble()*a.height}});
    QJsonArray out;
    for (auto p : points) out.append(QJsonArray({p.x,p.y}));
    return out;
}
Frame imageFrame(std::shared_ptr<const ImageAsset> image) {
    PreparedFrameBuilder builder(27,18);
    builder.appendImage(std::move(image),{0,0},{27,0},{0,18});
    return std::move(builder).finish();
}

TEST_F(RenderImageTest, ChangedFrameRetainsOnlyUnchangedImageUploads) {
    auto image=std::make_shared<ImagePixels>();
    image->width=image->height=1; image->rgba={255,0,0,255};
    auto first=std::make_shared<const lc::rhi::CachedFrame>(imageFrame(image));
    const auto a=renderer->render(first);
    auto moved=imageFrame(image);
    moved.imageVertices[0].x=1;
    auto second=std::make_shared<const lc::rhi::CachedFrame>(moved,first);
    EXPECT_EQ(first->frame().images[0],second->frame().images[0]);
    renderer->render(second);
    EXPECT_EQ(1u,renderer->imageCacheStats().uploads);
    image->rgba={0,255,0,255};
    auto third=std::make_shared<const lc::rhi::CachedFrame>(imageFrame(image),second);
    EXPECT_NE(second->frame().images[0],third->frame().images[0]);
    const auto b=renderer->render(third);
    EXPECT_NE(a.rgba,b.rgba);
    EXPECT_EQ(2u,renderer->imageCacheStats().uploads);
    EXPECT_EQ(a.rgba,renderer->render(first).rgba); // Caller mutation cannot alter retained pixels.
}
QJsonArray probe(const Snapshot& image) {
    check(image.rgba.size()==27*18*4,"Invalid image readback");
    QJsonArray pixel;
    const std::size_t i=(4*27+4)*4; // Center of the first texel.
    for (int c=0;c<4;++c) pixel.append(int(image.rgba[i+c]));
    return pixel;
}
void recordImage(const char* variant,QJsonObject values) {
    ::testing::Test::RecordProperty("r3_case",std::string("image.")+variant);
    ::testing::Test::RecordProperty("r3_observations",QJsonDocument(values).toJson(QJsonDocument::Compact).toStdString());
}
TEST_F(RenderImageTest, ImageOrdinary) {
    const FixtureCase c(contractDataset("image"),"ordinary");
    auto a=asset(c);
    check(integer(c.input("stride","integer","byte"))==a.width*4 &&
          !c.input("file-name","text","none").toString().isEmpty(),"Invalid image fixture metadata");
    // The fixture describes PNG's straight channels, including RGB at alpha zero.
    // The production asset is premultiplied, so check its conversion separately.
    const auto straight=QImage::fromData(payload(c.input("png-base64","text","none")),"PNG")
        .convertToFormat(QImage::Format_RGBA8888);
    check(straight.size()==QSize(a.width,a.height),"Invalid straight image");
    QJsonArray rgba;
    for (int y=0;y<a.height;++y) for (int x=0;x<a.width;++x) {
        const auto* p=straight.constScanLine(y)+x*4;
        const auto offset=(std::size_t(y)*a.width+x)*4;
        for (int ch=0;ch<4;++ch) {
            rgba.append(int(p[ch]));
            const int expected=ch==3 ? p[ch] : (int(p[ch])*p[3]+127)/255;
            check(std::abs(int(a.rgba[offset+ch])-expected)<=1,"Invalid premultiplied image");
        }
    }
    recordImage("ordinary",{{"decoded-rgba",rgba},{"corners",corners(a,c)}});
}
TEST_F(RenderImageTest, ImageMirrored) {
    const FixtureCase c(contractDataset("image"),"mirrored");
    recordImage("mirrored",{{"corners",corners(asset(c),c)}});
}
TEST_F(RenderImageTest, ImageEmpty) {
    const FixtureCase c(contractDataset("image"),"empty");
    RecordingAdapter painter([](const std::string&)->std::shared_ptr<const ImagePixels>{return {};});
    const auto id=painter.image_create(c.input("file-name","text","none").toString().toStdString());
    recordImage("empty",{{"diagnostic",id<0 ? "image-unavailable" : ""},{"accepted-output-count",int(id>=0)}});
}
TEST_F(RenderImageTest, ImageLimit) {
    const FixtureCase c(contractDataset("image"),"limit");
    const auto limit=integer(c.input("decoded-byte-limit","integer","byte"),1);
    const auto requested=integer(c.input("requested-bytes","integer","byte"),1);
    QImage image(3,requested/12,QImage::Format_RGBA8888);
    image.fill(Qt::red);
    QByteArray png; QBuffer buffer(&png); check(buffer.open(QIODevice::WriteOnly) && image.save(&buffer,"PNG"),"PNG encoding failed");
    std::string diagnostic; int accepted=0;
    try { decodeImage(png,limit); ++accepted; }
    catch (const std::invalid_argument& e) {
        if (std::string(e.what())!="image-budget-limit") throw;
        diagnostic="decoded-image-limit";
    }
    recordImage("limit",{{"diagnostic",QString::fromStdString(diagnostic)},{"accepted-output-count",accepted}});
}
TEST_F(RenderImageTest, ImageStale) {
    const FixtureCase c(contractDataset("image"),"stale");
    check(c.input("operations","strings","none").toArray()==QJsonArray({"create-image","destroy-handle","use-destroyed-handle"}),"Invalid stale sequence");
    auto a=std::make_shared<const ImageAsset>(ImageAsset{1,1,{255,0,0,255}});
    RecordingAdapter painter([a](const std::string&){return a;});
    const auto id=painter.image_create("test"); painter.image_destroy(id);
    std::string diagnostic; int accepted=0;
    try { painter.image(id,1,0,0,1,0,0); ++accepted; }
    catch (const std::invalid_argument& e) { diagnostic=e.what(); }
    recordImage("stale",{{"diagnostic",QString::fromStdString(diagnostic)},{"accepted-output-count",accepted}});
}
TEST_F(RenderImageTest, ImageRetained) {
    const FixtureCase c(contractDataset("image"),"retained");
    const auto png=payload(c.input("png-base64","text","none"));
    int decodes=0;
    RecordingAdapter painter([&](const std::string&){++decodes; return std::make_shared<const ImageAsset>(decodeImage(png));});
    const auto name=c.input("file-name","text","none").toString().toStdString();
    const int count=integer(c.input("acquire-count","integer","count"),1,4096);
    const auto id=painter.image_create(name);
    for (int i=1;i<count;++i) check(painter.image_create(name)==id,"Image handle not reused");
    painter.new_device_size(27,18); painter.image(id,9,0,0,-9,0,18);
    const auto frame=painter.prepareFrame();
    auto cached=std::make_shared<const lc::rhi::CachedFrame>(frame);
    painter.image_destroy(id); painter.clear(0,0,0);
    const auto a=renderer->render(cached), b=renderer->render(frame);
    const auto p=probe(a);
    renderer->clearFrameCache();
    const auto live=renderer->imageCacheStats().live;
    recordImage("retained",{{"decode-count",decodes},{"retained-image-visible",p[0].toInt()>0},
        {"cached-uncached-equal",a.rgba==b.rgba},{"retained-opaque-pixel",p},{"settled-live-resources",qint64(live)}});
}
TEST_F(RenderImageTest, ImageReload) {
    const FixtureCase c(contractDataset("image"),"reload");
    check(c.input("asset-revisions","integers","count").toArray()==QJsonArray({1,2}),"Invalid image revisions");
    auto encoded=payload(c.input("png-base64","text","none"));
    int revision=1;
    RecordingAdapter painter([&](const std::string&){return std::make_shared<const ImageAsset>(decodeImage(encoded));});
    painter.new_device_size(27,18);
    const auto name=c.input("file-name","text","none").toString().toStdString();
    auto id=painter.image_create(name); painter.image(id,9,0,0,-9,0,18);
    auto old=std::make_shared<const lc::rhi::CachedFrame>(painter.prepareFrame());
    painter.clear(0,0,0); painter.image_destroy(id);
    encoded=payload(c.input("replacement-png-base64","text","none")); ++revision;
    id=painter.image_create(name); painter.image(id,9,0,0,-9,0,18);
    const auto current=painter.prepareFrame();
    auto cached=std::make_shared<const lc::rhi::CachedFrame>(current);
    const auto a=renderer->render(old), b=renderer->render(cached), d=renderer->render(current);
    renderer->clearFrameCache();
    const auto live=renderer->imageCacheStats().live;
    recordImage("reload",{{"retained-opaque-pixel",probe(a)},{"current-opaque-pixel",probe(b)},
        {"current-asset-revision",revision},{"cache-invalidated-for-new-revision",a.rgba!=b.rgba},
        {"cached-uncached-equal",b.rgba==d.rgba},{"settled-live-resources",qint64(live)}});
}
TEST_F(RenderImageTest, ImageOwnerRecreate) {
    const FixtureCase c(contractDataset("image"),"owner-recreate");
    check(c.input("owners","strings","none").toArray()==QJsonArray({"device-a","device-b"}) &&
          c.input("owner-generations","integers","count").toArray()==QJsonArray({1,1}) &&
          integer(c.input("entity-id","integer","count"))==42,"Invalid image owner fixture");
    auto image=std::make_shared<const ImageAsset>(asset(c));
    const auto frame=imageFrame(image);
    auto cached=std::make_shared<const lc::rhi::CachedFrame>(frame);
    auto other=lc::rhi::createOffscreenRenderer(nativeApi);
    int generationA=1,generationB=1;
    const auto a=renderer->render(cached), b=other->render(cached);
    renderer.reset();
    const auto survivor=other->render(cached);
    renderer=lc::rhi::createOffscreenRenderer(nativeApi); ++generationA;
    const auto recreated=renderer->render(cached), direct=renderer->render(frame);
    const bool separate=renderer->imageCacheStats().uploads>0 && other->imageCacheStats().uploads>0;
    renderer->clearFrameCache(); other->clearFrameCache();
    const auto live=renderer->imageCacheStats().live+other->imageCacheStats().live;
    recordImage("owner-recreate",{{"recreated-owner-generation",generationA},{"unaffected-owner-generation",generationB},
        {"survivor-readback-unchanged",a.rgba==b.rgba && b.rgba==survivor.rgba},
        {"recreated-cached-uncached-equal",recreated.rgba==direct.rgba},{"cross-device-resource-sharing",!separate},
        {"settled-live-resources",qint64(live)},{"survivor-opaque-pixel",probe(survivor)},
        {"recreated-opaque-pixel",probe(recreated)}});
}
TEST_F(RenderImageTest, ImageEviction) {
    const FixtureCase c(contractDataset("image"),"eviction");
    const auto limit=integer(c.input("decoded-byte-limit","integer","byte"),1);
    check(c.input("limit-kind","text","none")=="injected-renderer-policy","Invalid image cache policy");
    const auto payloads=c.input("png-payloads","strings","none").toArray();
    check(payloads.size()==3,"Invalid image cache fixture");
    lc::rhi::OffscreenOptions options; options.imageCacheBytes=limit;
    renderer=lc::rhi::createOffscreenRenderer(nativeApi,options);
    auto a=std::make_shared<const ImageAsset>(decodeImage(payload(payloads[0])));
    auto b=std::make_shared<const ImageAsset>(decodeImage(payload(payloads[1])));
    auto d=std::make_shared<const ImageAsset>(decodeImage(payload(payloads[2])));
    auto cached=std::make_shared<const lc::rhi::CachedFrame>(imageFrame(a));
    const auto pinned=renderer->render(cached);
    renderer->render(imageFrame(b));
    const auto incoming=renderer->render(imageFrame(d));
    const auto again=renderer->render(cached), direct=renderer->render(cached->frame());
    const auto stats=renderer->imageCacheStats();
    const auto uploads=stats.uploads;
    renderer->render(cached);
    const bool pinnedEvicted=renderer->imageCacheStats().uploads!=uploads;
    renderer->clearFrameCache();
    lc::rhi::OffscreenOptions bounded;
    bounded.frameCacheBytes = 47; // One packed bind vertex plus the 24-byte image exceeds this budget.
    bounded.imageCacheBytes = 48;
    auto budgetHost = lc::rhi::createOffscreenRenderer(nativeApi,bounded);
    auto retainedImage = std::make_shared<const lc::rhi::CachedFrame>(imageFrame(a));
    const auto first = budgetHost->render(retainedImage);
    const auto repeated = budgetHost->render(retainedImage);
    EXPECT_EQ(first.rgba,repeated.rgba);
    EXPECT_EQ(0u,budgetHost->frameCacheStats().uploads);
    EXPECT_EQ(1u,budgetHost->imageCacheStats().uploads);
    EXPECT_EQ(1u,budgetHost->imageCacheStats().hits);
    recordImage("eviction",{{"decoded-byte-limit-respected",stats.cachedBytes<=std::size_t(limit)},
        {"eviction-count",qint64(stats.evictions)},{"pinned-image-evicted",pinnedEvicted},
        {"pinned-opaque-pixel",probe(pinned)},{"incoming-opaque-pixel",probe(incoming)},
        {"cached-uncached-equal",again.rgba==direct.rgba},{"settled-live-resources",qint64(renderer->imageCacheStats().live)}});
}
}
