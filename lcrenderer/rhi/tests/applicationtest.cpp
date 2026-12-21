#include "nativefixture.h"
#include "documentpainter.h"
#include "documentcanvas.h"
#include <cad/storage/documentimpl.h>
#include <cad/storage/storagemanagerimpl.h>
#include <cad/primitive/line.h>
#include <cad/primitive/text.h>
#include <cad/primitive/image.h>
#include <cad/primitive/mtext.h>
#include <drawitems/lcvtext.h>
#include <drawitems/lclwpolyline.h>
#include <cad/primitive/lwpolyline.h>
#include <drawitems/lcvmtext.h>
#include <lcdrawoptions.h>
#include <cad/geometry/geoarea.h>
#include <drawitems/lcdimlinear.h>
#include <drawitems/lcdimaligned.h>
#include <drawitems/lcdimradial.h>
#include <drawitems/lcdimdiametric.h>
#include <drawitems/lcdimangular.h>
#include <drawitems/lcdimordinate.h>
#include <cad/operations/entitybuilder.h>
#include <cad/operations/layerops.h>
#include <QTemporaryDir>
#include <QRawFont>

namespace {
using namespace lc::rhi::test;
// Exercise the real DocumentCanvas through the production document painter.
using RenderApplicationCheck = lc::rhi::test::RenderBuildTest;
using RenderCadTextIntegration = lc::rhi::test::RenderBuildTest;
TEST_F(RenderApplicationCheck, ContinuousCadPolylineResolvesOverlapsOnce) {
    using P=lc::geo::Coordinate;
    auto poly=std::make_shared<lc::entity::LWPolyline>(
        std::vector<lc::entity::LWVertex2D>{{{8,8},1},{{24,8}},{{24,24}},{{8,24}}},
        0,0,0,true,P{0,0,1},std::make_shared<lc::meta::Layer>("poly"));
    auto painter=lc::rhi::createDocumentPainter();
    painter->new_device_size(40,40);painter->clear(0,0,0);painter->translate(0,40);
    painter->source_rgba(1,0,0,.5);painter->line_width(3);
    lc::viewer::LCLWPolyline(poly).draw(*painter,{},lc::geo::Area());
    const auto frame=painter->prepareFrame();
    ASSERT_EQ(1u,frame.draws.size());
    const auto image=renderer->render(frame);
    ASSERT_TRUE(image.targetReady);
    const auto red=[&](int x,int y) {return image.rgba[(y*40+x)*4];};
    EXPECT_NEAR(128,red(24,16),2); // Straight segment
    EXPECT_NEAR(128,red(23,15),2); // Joined corner, no second blend
    EXPECT_EQ(0,red(35,35));
}
TEST_F(RenderApplicationCheck, RecordedGeometryCacheMatchesFreshPixels) {
    auto painter=lc::rhi::createDocumentPainter();
    auto fresh=lc::rhi::createDocumentPainter();
    const auto draw=[](lc::viewer::render::RecordingAdapter& p, double x, bool green, double ratio) {
        p.new_device_size(64,64);
        p.clear(0,0,0);
        p.save(); p.translate(0,64);
        p.source_rgb(green ? 0 : 1,green ? 1 : 0,0);
        p.line_width(3);
        p.move_to(x,12); p.line_to(x+25,35); p.stroke();
        p.restore();
        return p.prepareFrame(ratio);
    };
    const auto first=renderer->render(draw(*painter,5,false,1));
    const auto recolored=renderer->render(draw(*painter,5,true,1));
    const auto reference=renderer->render(draw(*fresh,5,true,1));
    EXPECT_NE(first.rgba,recolored.rgba);
    EXPECT_EQ(reference.rgba,recolored.rgba);
    EXPECT_EQ(1u,painter->geometryCacheStats().hits);
    const auto edited=renderer->render(draw(*painter,9,true,1));
    EXPECT_NE(edited.rgba,recolored.rgba);
    EXPECT_EQ(2u,painter->geometryCacheStats().misses);
    const auto scaled=renderer->render(draw(*painter,9,true,1.25));
    EXPECT_EQ(3u,painter->geometryCacheStats().misses);
    EXPECT_EQ(scaled.rgba,renderer->render(draw(*fresh,9,true,1.25)).rgba);
}
TEST_F(RenderCadTextIntegration, DimensionFamiliesRenderTextAndGeometry) {
    using namespace lc;
    using P=geo::Coordinate;
    using namespace viewer;
    const auto layer=std::make_shared<meta::Layer>("dimensions");
    const auto attach=TextConst::Top_center;
    const auto spacing=TextConst::Exact;
    const P definition(30,55), text(45,65), a(20,25), b(70,25);
    std::vector<std::unique_ptr<LCVDrawItem>> items;
    items.emplace_back(new LCDimLinear(std::make_shared<entity::DimLinear>(definition,text,attach,0,1,spacing,"12",a,b,0,0,layer)));
    items.emplace_back(new LCDimAligned(std::make_shared<entity::DimAligned>(definition,text,attach,0,1,spacing,"12",a,b,layer)));
    items.emplace_back(new LCDimRadial(std::make_shared<entity::DimRadial>(a,text,attach,0,1,spacing,"12",b,0,layer)));
    items.emplace_back(new LCDimDiametric(std::make_shared<entity::DimDiametric>(a,text,attach,0,1,spacing,"12",b,0,layer)));
    items.emplace_back(new LCDimAngular(std::make_shared<entity::DimAngular>(definition,P(55,55),attach,0,1,spacing,"12",
        P(10,30),P(70,30),P(40,10),P(40,70),layer)));
    items.emplace_back(new LCDimOrdinate(std::make_shared<entity::DimOrdinate>(definition,text,attach,0,1,spacing,"12",a,b,true,layer)));
    const LcDrawOptions options;
    const geo::Area area(P(0,0),P(96,96));
    for (std::size_t i=0;i<items.size();++i) {
        SCOPED_TRACE(i);
        auto painter=lc::rhi::createDocumentPainter();
        painter->new_device_size(96,96); painter->clear(0,0,0); painter->translate(0,96); painter->source_rgb(1,1,1);
        items[i]->draw(*painter,options,area);
        const auto frame=painter->prepareFrame();
        ASSERT_FALSE(frame.images.empty()); // Glyphs were emitted by the real dimension drawable.
        ASSERT_FALSE(frame.vertices.empty() && frame.indices.empty() && frame.analyticLines.empty());
        const auto image=renderer->render(frame);
        ASSERT_TRUE(image.targetReady);
        bool ink=false;
        for (std::size_t p=0;p<image.rgba.size();p+=4) ink |= image.rgba[p]>64;
        EXPECT_TRUE(ink);
    }
}
TEST_F(RenderCadTextIntegration, CadTextAlignmentAndRotatedMText) {
    auto layer=std::make_shared<lc::meta::Layer>("text");
    const lc::geo::Coordinate insertion(45,35);
    const lc::geo::Area area(lc::geo::Coordinate(0,0),lc::geo::Coordinate(96,96));
    const lc::viewer::LcDrawOptions options;
    const auto bounds=[&](const lc::viewer::LCVDrawItem& item) {
        auto painter=lc::rhi::createDocumentPainter();
        painter->new_device_size(96,96); painter->clear(0,0,0); painter->translate(0,96);
        painter->source_rgb(1,1,1);
        item.draw(*painter,options,area);
        const auto image=renderer->render(painter->prepareFrame());
        int left=96,top=96,right=-1,bottom=-1;
        for (int y=0;y<96;++y) for (int x=0;x<96;++x) {
            const auto i=(y*96+x)*4;
            if (image.rgba.at(i)>64) {
                left=std::min(left,x); right=std::max(right,x);
                top=std::min(top,y); bottom=std::max(bottom,y);
            }
        }
        check(right>=left && bottom>=top,"CAD text produced no ink");
        return std::array<int,4>{{left,top,right,bottom}};
    };
    const auto text=[&](lc::TextConst::HAlign align) {
        return std::make_shared<lc::entity::Text>(insertion,"H ",12,0,"STANDARD",lc::TextConst::None,
            align,lc::TextConst::VABaseline,layer);
    };
    const auto left=bounds(lc::viewer::LCVText(text(lc::TextConst::HALeft)));
    const auto right=bounds(lc::viewer::LCVText(text(lc::TextConst::HARight)));
    EXPECT_LT(right[0],left[0]);
    EXPECT_EQ(left[1],right[1]);
    const auto multiline=[&](const char* value) {
        return std::make_shared<lc::entity::MText>(insertion,value,12,1.5707963267948966,"STANDARD",
            lc::TextConst::None,lc::TextConst::HALeft,lc::TextConst::VABaseline,false,false,false,false,0,
            lc::TextConst::LeftToRight,1,lc::TextConst::Exact,layer);
    };
    const auto one=bounds(lc::viewer::LCVMText(multiline("H")));
    const auto two=bounds(lc::viewer::LCVMText(multiline("H\nH")));
    EXPECT_GT(two[2]-two[0],one[2]-one[0]+10);
    EXPECT_EQ(one[1],two[1]);
    EXPECT_EQ(one[3],two[3]);
    auto painter=lc::rhi::createDocumentPainter();
    painter->new_device_size(96,96);
    painter->font_size(7,true);
    const auto before=painter->text_extends("HH").width;
    lc::viewer::LCVText(text(lc::TextConst::HALeft)).draw(*painter,options,area);
    EXPECT_DOUBLE_EQ(before,painter->text_extends("HH").width);
    lc::viewer::LCVMText(multiline("H")).draw(*painter,options,area);
    EXPECT_DOUBLE_EQ(before,painter->text_extends("HH").width);
}
TEST_F(RenderApplicationCheck, AppCanvasSmokeOrdinary) {
    const FixtureCase c(contractDataset("app-canvas-smoke"), "ordinary");
    c.keys({"through-document-canvas","size","dpr","model-to-device","line","line-width",
            "line-rgba","font-asset","font-text","font-size","png-base64","image-insertion",
            "image-basis","probe-pixels","font-baseline","font-rgba","glyph-probe-region"});
    check(c.input("through-document-canvas","boolean","none").toBool() &&
          c.input("font-asset","asset","none")=="abeezee" &&
          c.input("line-rgba","bytes","8bit-channel").toArray()==QJsonArray({255,0,0,255}) &&
          c.input("font-rgba","bytes","8bit-channel").toArray()==QJsonArray({255,255,255,255}) &&
          c.input("dpr","number","ratio").toDouble()==1 &&
          c.input("model-to-device","matrix3","none").toArray()==QJsonArray({1,0,0,0,-1,64,0,0,1}),
          "Unsupported application canvas transform");
    const auto size=c.input("size","integers","physical-pixel").toArray();
    check(size==QJsonArray({64,64}),"Unsupported canvas size");
    QTemporaryDir assets;
    check(assets.isValid(),"Cannot create canvas fixture directory");
    const auto png=QByteArray::fromBase64(c.input("png-base64","text","none").toString().toLatin1());
    const auto decoded=QImage::fromData(png,"PNG");
    check(decoded.size()==QSize(3,2),"Unsupported canvas image dimensions");
    QFile image(assets.filePath("fixture.png"));
    check(image.open(QIODevice::WriteOnly) && image.write(png)==png.size(),"Cannot write canvas fixture");
    image.close();
    int imageRequests=0;
    auto painter=lc::rhi::createDocumentPainter([&] { ++imageRequests; return assets.path().toStdString(); });
    auto storage=std::make_shared<lc::storage::StorageManagerImpl>();
    auto doc=std::make_shared<lc::storage::DocumentImpl>(storage);
    auto red=std::make_shared<lc::meta::Layer>("red",lc::meta::MetaLineWidthByValue(
        c.input("line-width","number","physical-pixel").toDouble()),lc::Color(255,0,0));
    auto add=std::make_shared<lc::operation::AddLayer>(doc,red); add->execute();
    const auto layer=doc->layerByName("0");
    const auto coord=[](const QJsonValue& value) {
        const auto a=value.toArray(); check(a.size()==2,"Invalid canvas coordinate");
        return lc::geo::Coordinate(a[0].toDouble(),a[1].toDouble());
    };
    const auto line=c.input("line","points2","model").toArray();
    const auto baseline=coord(c.input("font-baseline","vec2","model"));
    const auto insertion=coord(c.input("image-insertion","vec2","model"));
    const auto basis=c.input("image-basis","points2","model").toArray();
    check(line.size()==2 && basis.size()==2,"Invalid canvas geometry");
    auto entities=std::make_shared<lc::operation::EntityBuilder>(doc);
    entities->appendEntity(std::make_shared<lc::entity::Line>(coord(line[0]),coord(line[1]),red));
    entities->appendEntity(std::make_shared<lc::entity::Text>(baseline,
        c.input("font-text","text","none").toString().toStdString(),
        c.input("font-size","number","model").toDouble(),0,"STANDARD",
        lc::TextConst::DrawingDirection::None,lc::TextConst::HALeft,lc::TextConst::VABaseline,layer));
    // The fixture specifies the top-left pixel and downward basis. CAD images
    // store the lower-left base and an upward basis.
    const auto u=coord(basis[0]), v=coord(basis[1]);
    const auto base=lc::geo::Coordinate(insertion.x()+decoded.height()*v.x(),insertion.y()+decoded.height()*v.y());
    entities->appendEntity(std::make_shared<lc::entity::Image>("fixture.png",base,u,
        lc::geo::Coordinate(-v.x(),-v.y()),decoded.width(),decoded.height(),0,0,0,layer));
    entities->execute();
    lc::viewer::DocumentCanvas canvas(doc);
    canvas.setBackgroundColor(lc::Color(0,0,0));
    canvas.setEntityOpacityScale(1);
    canvas.setImageOutline(false);
    canvas.newDeviceSize(64,64); painter->new_device_size(64,64); painter->translate(0,64);
    canvas.render(*painter,lc::viewer::VIEWER_BACKGROUND);
    canvas.render(*painter,lc::viewer::VIEWER_DOCUMENT);
    const auto frame=painter->prepareFrame();
    check(imageRequests==1 && frame.images.size()>=2,"Unexpected canvas asset requests");
    const auto result=renderer->render(frame);
    check(result.targetReady && result.rgba.size()==64u*64u*4u,"Incomplete canvas frame");
    QJsonArray landmarks;
    for (const auto& point : c.input("probe-pixels","points2","physical-pixel").toArray()) {
        const auto xy=point.toArray(); check(xy.size()==2,"Invalid canvas probe");
        const auto offset=(std::size_t(integer(xy[1],0,63))*64+integer(xy[0],0,63))*4;
        for (int k=0;k<4;++k) landmarks.append(int(result.rgba[offset+k]));
    }
    QFile font(":/librecad/rhi/ABeeZee-Regular.otf");
    check(font.open(QIODevice::ReadOnly),"Missing embedded canvas font");
    QRawFont raw(font.readAll(),1000,QFont::PreferNoHinting);
    check(raw.isValid() && raw.unitsPerEm()==1000,"Invalid embedded canvas font");
    const auto glyph=raw.glyphIndexesForString(c.input("font-text","text","none").toString());
    QPointF advance;
    check(glyph.size()==1 && raw.advancesForGlyphIndexes(glyph.constData(),&advance,1,QRawFont::UseDesignMetrics),
          "Missing canvas font metrics");
    const auto region=c.input("glyph-probe-region","numbers","physical-pixel").toArray();
    check(region.size()==4,"Invalid glyph probe");
    bool ink=false;
    for (int y=integer(region[1],0,63);y<=integer(region[3],0,63);++y)
        for (int x=integer(region[0],0,63);x<=integer(region[2],0,63);++x) {
            const auto i=(y*64+x)*4;
            ink |= result.rgba[i]>160 && result.rgba[i+1]>160 && result.rgba[i+2]>160;
        }
    const char* backend=info.api==Api::Metal ? "metal" : info.api==Api::Vulkan ? "vulkan" : "unknown";
    const QJsonObject observed{{"actual-backend",backend},{"landmark-rgba",landmarks},
        {"font-advance",int(std::lround(advance.x()))},{"completed-current-frame",result.targetReady},
        {"source-only-asset-load-count",imageRequests-1},{"glyph-readback-has-ink",ink}};
    RecordProperty("r4_case","app-canvas-smoke.ordinary");
    RecordProperty("r4_observations",QJsonDocument(observed).toJson(QJsonDocument::Compact).toStdString());
}
TEST_F(RenderApplicationCheck, AppCanvasSmokeEmpty) {
    const FixtureCase c(contractDataset("app-canvas-smoke"),"empty");
    c.keys({"through-document-canvas","document-entity-count","background"});
    check(c.input("through-document-canvas","boolean","none").toBool() &&
          integer(c.input("document-entity-count","integer","count"))==0,"Invalid empty canvas fixture");
    const auto bg=c.input("background","bytes","8bit-channel").toArray();
    check(bg==QJsonArray({0,0,0,255}),"Unsupported canvas background");
    auto storage=std::make_shared<lc::storage::StorageManagerImpl>();
    auto doc=std::make_shared<lc::storage::DocumentImpl>(storage);
    lc::viewer::DocumentCanvas canvas(doc);
    canvas.setBackgroundColor(lc::Color(0,0,0)); canvas.newDeviceSize(64,64);
    auto painter=lc::rhi::createDocumentPainter();
    painter->new_device_size(64,64);
    canvas.render(*painter,lc::viewer::VIEWER_BACKGROUND);
    canvas.render(*painter,lc::viewer::VIEWER_DOCUMENT);
    const auto result=renderer->render(painter->prepareFrame());
    check(result.targetReady && result.rgba.size()==64u*64u*4u,"Incomplete empty canvas");
    for (std::size_t i=0;i<result.rgba.size();i+=4)
        ASSERT_TRUE(result.rgba[i]==0 && result.rgba[i+1]==0 && result.rgba[i+2]==0 && result.rgba[i+3]==255);
    RecordProperty("r4_case","app-canvas-smoke.empty");
    QJsonArray actual;
    for (int i=0;i<4;++i) actual.append(int(result.rgba[i]));
    RecordProperty("r4_observations",QJsonDocument(QJsonObject{
        {"background-rgba",actual},{"completed-current-frame",result.targetReady}
    }).toJson(QJsonDocument::Compact).toStdString());
}
TEST_F(RenderApplicationCheck, AppCanvasSmokeLimit) {
    const FixtureCase c(contractDataset("app-canvas-smoke"),"limit");
    c.keys({"command-limit","requested-commands"});
    lc::viewer::render::RecordingLimits limits;
    limits.commands=integer(c.input("command-limit","integer","count"));
    const int requested=integer(c.input("requested-commands","integer","count"));
    lc::viewer::render::RecordingAdapter painter({},lc::viewer::render::RecordingAdapter::Coordinates::Cad,limits);
    painter.new_device_size(64,64);
    std::string diagnostic;
    int accepted=0;
    try {
        for (int i=0;i<requested;++i) { painter.rectangle(i,0,1,1); painter.fill(); }
        const auto frame=painter.prepareFrame();
        if (renderer->render(frame).targetReady) ++accepted;
    } catch (const std::invalid_argument& e) {
        if (std::string(e.what())=="command-limit") diagnostic="scene-command-limit";
        else throw;
    }
    RecordProperty("r4_case","app-canvas-smoke.limit");
    RecordProperty("r4_observations",QJsonDocument(QJsonObject{
        {"diagnostic",QString::fromStdString(diagnostic)},{"accepted-output-count",accepted}
    }).toJson(QJsonDocument::Compact).toStdString());
}

}
