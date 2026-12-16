#include "nativefixture.h"
#include "fontface_p.h"
#include "textpainter_p.h"
#include "documentpainter.h"
#include "painters/textunicode.h"
#include "viewersettings.h"
#include <QRawFont>
#include <QDir>
#include <QTemporaryDir>

namespace {
using namespace lc::rhi::test;
using namespace lc::rhi::detail;
using lc::viewer::render::decodeText;
using RenderTextTest = RenderBuildTest;

QByteArray fontBytes() {
    QFile file(QString::fromUtf8(LC_RENDERER_FONT_PATH));
    check(file.open(QIODevice::ReadOnly), "Cannot open pinned font");
    return file.readAll();
}
std::string utf8(const FixtureCase& c) {
    const auto bytes=c.input("utf8-bytes","bytes","byte").toArray();
    std::string value;
    for (const auto& byte : bytes) value.push_back(char(integer(byte,0,255)));
    return value;
}
QJsonArray numbers(const std::vector<Glyph>& glyphs, bool advances) {
    QJsonArray result;
    for (const auto& glyph : glyphs)
        result.append(int(std::lround(advances ? glyph.advanceX : glyph.left)));
    return result;
}
void record(const char* variant, QJsonObject values) {
    const std::string name=variant;
    ::testing::Test::RecordProperty("r3_case",name.find("mtext-")==0
        ? "mtext."+name.substr(6) : "text."+name);
    ::testing::Test::RecordProperty("r3_observations",QJsonDocument(values).toJson(QJsonDocument::Compact).toStdString());
}
bool ink(const lc::viewer::render::Snapshot& image) {
    for (int y=21;y<31;++y) for (int x=2;x<10;++x) {
        const auto i=(std::size_t(y)*image.width+x)*4;
        if (image.rgba.at(i)>32 && image.rgba.at(i+1)>32 && image.rgba.at(i+2)>32) return true;
    }
    return false;
}
bool anyInk(const lc::viewer::render::Snapshot& image) {
    for (std::size_t i=0;i+3<image.rgba.size();i+=4)
        if (image.rgba[i]>32 && image.rgba[i+1]>32 && image.rgba[i+2]>32) return true;
    return false;
}
void common(const FixtureCase& c) {
    check(c.input("font-asset","asset","none")=="abeezee" &&
          c.input("font-family","text","none")=="ABeeZee" &&
          integer(c.input("units-per-em","integer","font-unit"))==1000 &&
          !c.input("hinting","boolean","none").toBool() &&
          c.input("font-style","text","none")=="Regular" &&
          c.input("viewport","integers","physical-pixel").toArray()==QJsonArray({32,32}) &&
          c.input("baseline","vec2","model").toArray()==QJsonArray({2,3}) &&
          c.input("model-to-device","matrix3","none").toArray()==QJsonArray({1,0,0,0,-1,32,0,0,1}) &&
          c.input("glyph-probe-region","numbers","physical-pixel").toArray()==QJsonArray({2,21,10,31}) &&
          c.input("glyph-rgba","bytes","8bit-channel").toArray()==QJsonArray({255,255,255,255}) &&
          c.input("background-rgba","bytes","8bit-channel").toArray()==QJsonArray({0,0,0,255}),"Unsupported text fixture");
}
TEST_F(RenderTextTest, TextOrdinary) {
    const FixtureCase c(contractDataset("text"),"ordinary");
    c.keys({"font-asset","font-family","units-per-em","utf8-bytes","font-size","hinting","baseline",
            "font-style","metrics-query-before-frame","operations","viewport","model-to-device",
            "glyph-probe-region","glyph-rgba","background-rgba"});
    check(c.input("font-asset","asset","none")=="abeezee" &&
          c.input("font-family","text","none")=="ABeeZee" &&
          c.input("font-style","text","none")=="Regular" &&
          !c.input("hinting","boolean","none").toBool() &&
          c.input("metrics-query-before-frame","boolean","none").toBool(),"Unsupported text fixture");
    const auto bytes=fontBytes();
    FontRegistry fonts; fonts.add("ABeeZee",FontStyle::Regular,bytes);
    const int units=integer(c.input("units-per-em","integer","font-unit"));
    auto face=fonts.open("ABeeZee",FontStyle::Regular,units,2048,4u*1024u*1024u);
    const auto glyphs=face->layout(utf8(c));
    QJsonArray ids;
    for (const auto& glyph : glyphs) ids.append(int(glyph.index));
    const auto baseline=c.input("baseline","vec2","model").toArray();
    const auto size=c.input("viewport","integers","physical-pixel").toArray();
    check(baseline.size()==2 && size==QJsonArray({32,32}) &&
          c.input("model-to-device","matrix3","none").toArray()==QJsonArray({1,0,0,0,-1,32,0,0,1}) &&
          c.input("glyph-probe-region","numbers","physical-pixel").toArray()==QJsonArray({2,21,10,31}) &&
          c.input("glyph-rgba","bytes","8bit-channel").toArray()==QJsonArray({255,255,255,255}) &&
          c.input("background-rgba","bytes","8bit-channel").toArray()==QJsonArray({0,0,0,255}),"Unsupported text geometry");
    auto registry=std::make_shared<FontRegistry>();
    registry->add("ABeeZee",FontStyle::Regular,bytes);
    TextPainter painter(registry,"ABeeZee");
    painter.new_device_size(32,32); painter.clear(0,0,0); painter.translate(0,32);
    painter.select_font_face("ABeeZee","REGULAR");
    const double sizeModel=c.input("font-size","number","model").toDouble();
    painter.font_size(sizeModel,false);
    const auto text=utf8(c);
    const auto metrics=painter.text_extends(text.c_str());
    painter.source_rgb(1,1,1);
    painter.move_to(baseline[0].toDouble(),baseline[1].toDouble()); painter.text(text.c_str());
    const auto image=renderer->render(painter.prepareFrame());
    QJsonArray families;
    for (const auto& family : painter.getFontList()) families.append(QString::fromStdString(family));
    record("ordinary",{{"glyph-ids",ids},{"raw-advances",numbers(glyphs,true)},
        {"raw-left-bearings",numbers(glyphs,false)},{"model-advance",metrics.x_advance},
        {"baseline",baseline},{"font-list-contains",families},{"metrics-ready-before-frame",metrics.x_advance>0},
        {"glyph-readback-has-ink",ink(image)}});
}
TEST_F(RenderTextTest, TextEmpty) {
    const FixtureCase c(contractDataset("text"),"empty");
    check(c.input("font-asset","asset","none")=="abeezee","Unsupported font asset");
    auto fonts=std::make_shared<FontRegistry>();
    fonts->add("ABeeZee",FontStyle::Regular,fontBytes());
    auto face=fonts->open("ABeeZee",FontStyle::Regular,10,128,16384);
    const auto glyphs=face->layout(utf8(c));
    TextPainter painter(fonts,"ABeeZee");
    painter.new_device_size(32,32); painter.font_size(10,true); painter.move_to(2,3);
    const auto empty=utf8(c);
    const auto advance=painter.text_extends(empty.c_str()).x_advance;
    painter.text(empty.c_str());
    const auto frame=painter.prepareFrame();
    check(glyphs.empty() && advance==0,"Empty text has nonzero advance");
    record("empty",{{"raw-advance",int(std::lround(advance))},{"draw-count",int(frame.draws.size())}});
}
TEST_F(RenderTextTest, TextLatin) {
    const FixtureCase c(contractDataset("text"),"latin");
    const auto value=utf8(c);
    FontFace face(fontBytes(),1000,2048,4u*1024u*1024u);
    const auto glyphs=face.layout(value);
    QJsonArray codes,ids;
    for (auto code : decodeText(value)) codes.append(int(code));
    for (const auto& glyph : glyphs) ids.append(int(glyph.index));
    check(glyphs.size()==1,"Expected one glyph");
    record("latin",{{"decoded-codepoints",codes},{"glyph-ids",ids},{"raw-advance",int(std::lround(glyphs[0].advanceX))}});
}
TEST_F(RenderTextTest, TextSupplementary) {
    const FixtureCase c(contractDataset("text"),"supplementary");
    check(c.input("fallback-policy","text","none")=="visible-notdef","Unsupported fallback");
    const auto value=utf8(c);
    FontFace face(fontBytes(),1000,2048,4u*1024u*1024u);
    const auto glyphs=face.layout(value);
    QJsonArray codes,ids; int missing=0;
    for (auto code : decodeText(value)) codes.append(int(code));
    for (const auto& glyph : glyphs) { ids.append(int(glyph.index)); missing += glyph.index==0; }
    check(glyphs.size()==1 && glyphs[0].hasBitmap,"Missing visible fallback");
    record("supplementary",{{"decoded-codepoints",codes},{"glyph-ids",ids},
        {"raw-advance",int(std::lround(glyphs[0].advanceX))},{"missing-glyph-count",missing}});
}
TEST_F(RenderTextTest, TextInvalidUtf8) {
    const FixtureCase c(contractDataset("text"),"invalid-utf8");
    std::string diagnostic; int accepted=0;
    try { decodeText(utf8(c)); ++accepted; }
    catch (const std::invalid_argument& e) { diagnostic=e.what(); }
    record("invalid-utf8",{{"diagnostic",QString::fromStdString(diagnostic)},{"accepted-output-count",accepted}});
}
TEST_F(RenderTextTest, TextMissingFont) {
    const FixtureCase c(contractDataset("text"),"missing-font");
    check(c.input("asset-fault","text","none")=="font-open-unavailable","Unsupported font fault");
    FontRegistry fonts; std::string diagnostic; int accepted=0;
    try { fonts.open("unavailable",FontStyle::Regular,10,128,16384); ++accepted; }
    catch (const std::invalid_argument& e) { diagnostic=e.what(); }
    record("missing-font",{{"diagnostic",QString::fromStdString(diagnostic)},{"accepted-output-count",accepted}});
}
TEST_F(RenderTextTest, TextLimit) {
    const FixtureCase c(contractDataset("text"),"limit");
    check(integer(c.input("page-limit","integer","count"))==1 &&
          integer(c.input("requested-pages","integer","count"))==2,"Unsupported atlas limit");
    // Force the second page through the same bounded atlas allocator.
    lc::viewer::render::GlyphAtlas bounded(8,64);
    std::string diagnostic; int accepted=0;
    try {
        const std::vector<std::uint8_t> pixels(36,255);
        bounded.append(6,6,6,pixels);
        bounded.append(6,6,6,pixels);
        ++accepted;
    } catch (const std::invalid_argument& e) {
        if (std::string(e.what())!="atlas-budget-limit") throw;
        diagnostic="glyph-atlas-limit";
    }
    record("limit",{{"diagnostic",QString::fromStdString(diagnostic)},{"accepted-output-count",accepted}});
}
std::shared_ptr<FontRegistry> registry() {
    auto fonts=std::make_shared<FontRegistry>();
    fonts->add("ABeeZee",FontStyle::Regular,fontBytes());
    return fonts;
}
TEST_F(RenderTextTest, DocumentPainterLoadsConfiguredFonts) {
    const QRawFont font(fontBytes(),16,QFont::PreferNoHinting);
    check(font.isValid(),"Invalid pinned font");
    const auto hasFamily=[&](const std::vector<std::string>& families) {
        return std::find(families.begin(),families.end(),font.familyName().toStdString())!=families.end();
    };
    QTemporaryDir directory;
    check(directory.isValid(),"Cannot create font directory");
    QFile copy(directory.filePath("custom.otf"));
    const auto bytes=fontBytes();
    check(copy.open(QIODevice::WriteOnly) && copy.write(bytes)==bytes.size(),"Cannot write font fixture");
    copy.close();
    auto& settings=lc::viewer::viewerModuleSettings();
    struct Restore {
        lc::storage::settings::ModuleSettings& settings;
        lc::storage::settings::StringSettingValue value;
        ~Restore() { settings.set(SETTINGS_GL_FONT_PATH,value); }
    } restore{settings,lc::storage::settings::StringSettingValue(settings.get(SETTINGS_GL_FONT_PATH)->getString())};
    lc::storage::settings::StringSettingValue path(directory.path().toStdString());
    settings.set(SETTINGS_GL_FONT_PATH,path);
    const auto painter=lc::rhi::createDocumentPainter();
    const auto families=painter->getFontList();
    check(hasFamily(families) && std::find(families.begin(),families.end(),"custom")!=families.end(),
          "Configured CAD fonts were not loaded by the document factory");
    painter->select_font_face("custom","REGULAR");
    painter->font_size(10,true);
    check(painter->text_extends("H").x_advance>0,"Configured CAD font has no metrics");
}
TEST_F(RenderTextTest, TextMetricsIncludeTrailingSpaces) {
    auto painter=lc::rhi::createDocumentPainter();
    painter->font_size(10,true);
    const auto glyph=painter->text_extends("H"), padded=painter->text_extends("H ");
    EXPECT_GT(padded.width,glyph.width);
    EXPECT_DOUBLE_EQ(padded.width,padded.x_advance);
    EXPECT_DOUBLE_EQ(painter->text_extends("  ").width,painter->text_extends("  ").x_advance);
}
TEST_F(RenderTextTest, DocumentFontDirectoryRelocation) {
    QTemporaryDir root;
    ASSERT_TRUE(root.isValid());
    const QDir dir(root.path());
    ASSERT_TRUE(QDir().mkpath(dir.filePath("bin")));
    ASSERT_TRUE(QDir().mkpath(dir.filePath("share/librecad/fonts")));
    ASSERT_TRUE(QDir().mkpath(dir.filePath("Contents/MacOS")));
    ASSERT_TRUE(QDir().mkpath(dir.filePath("Contents/Resources/librecad/fonts")));
    const auto installed=dir.filePath("share/librecad/fonts/ABeeZee-Regular.otf");
    const auto bundle=dir.filePath("Contents/Resources/librecad/fonts/ABeeZee-Regular.otf");
    ASSERT_TRUE(QFile::copy(QString::fromUtf8(LC_RENDERER_FONT_PATH),installed));
    ASSERT_TRUE(QFile::copy(QString::fromUtf8(LC_RENDERER_FONT_PATH),bundle));
    const auto resolve=[&](const QString& exe) {
        return documentFontDirectory("source","source",exe,dir.filePath("build/bin"),"../share/librecad/fonts");
    };
    EXPECT_EQ(dir.filePath("share/librecad/fonts").toStdString(),resolve(dir.filePath("bin")));
    EXPECT_EQ(QDir(dir.filePath("Contents/Resources/librecad/fonts")).absolutePath().toStdString(),
              resolve(dir.filePath("Contents/MacOS")));
    EXPECT_EQ("source",resolve(dir.filePath("build/bin")));
    EXPECT_EQ("custom",documentFontDirectory("custom","source",dir.filePath("bin"),"build","fonts"));
    EXPECT_TRUE(QFile::remove(installed));
    EXPECT_TRUE(resolve(dir.filePath("bin")).empty());
}
lc::viewer::render::Frame frame(std::shared_ptr<FontRegistry> fonts,double size,const char* value="H") {
    TextPainter p(fonts,"ABeeZee");
    p.new_device_size(32,32); p.clear(0,0,0); p.translate(0,32);
    p.select_font_face("ABeeZee","REGULAR"); p.font_size(size,false);
    p.source_rgb(1,1,1); p.move_to(2,3); p.text(value);
    return p.prepareFrame();
}
TEST_F(RenderTextTest, TextCacheRetained) {
    const FixtureCase fixture(contractDataset("text"),"cache-retained"); common(fixture);
    check(utf8(fixture)=="H" && fixture.input("font-size","number","model").toDouble()==10 &&
          fixture.input("next-font-size","number","model").toDouble()==20 &&
          fixture.input("operations","strings","none").toArray()==QJsonArray({"record-cached-h",
          "record-uncached-h","change-font-size","submit-recorded-snapshots","readback-both","drain",
          "release-cache-and-host"}),"Unsupported retained text sequence");
    auto fonts=registry();
    const auto a=frame(fonts,10), b=frame(fonts,10);
    auto cached=std::make_shared<const lc::rhi::CachedFrame>(a);
    const auto c=renderer->render(cached), d=renderer->render(b);
    const bool equal=c.rgba==d.rgba, hasInk=ink(c);
    renderer->clearFrameCache();
    TextPainter metrics(fonts,"ABeeZee"); metrics.font_size(10,true);
    const auto advance=metrics.text_extends("H").x_advance;
    metrics.font_size(20,true);
    std::weak_ptr<const lc::rhi::CachedFrame> weak=cached;
    cached.reset();
    const auto live=renderer->imageCacheStats().live;
    renderer.reset();
    record("cache-retained",{{"cached-uncached-equal",equal},{"glyph-readback-has-ink",hasInk},
        {"recorded-model-advance",advance},{"settled-live-resources",int(!weak.expired())+int(live)}});
}
TEST_F(RenderTextTest, TextReload) {
    const FixtureCase fixture(contractDataset("text"),"reload"); common(fixture);
    check(utf8(fixture)=="H" && fixture.input("font-size","number","model").toDouble()==10 &&
          fixture.input("next-font-size","number","model").toDouble()==20 &&
          fixture.input("asset-revisions","integers","count").toArray()==QJsonArray({1,2}) &&
          fixture.input("revision-kind","text","none")=="injected-asset-revision" &&
          fixture.input("operations","strings","none").toArray()==QJsonArray({"record-cached-h-revision-1",
          "change-font-size","reload-same-pinned-font-revision-2","submit-old-snapshot",
          "record-cached-and-uncached-h-revision-2","readback-old-and-new","drain","release-cache-and-host"}),
          "Unsupported reload sequence");
    auto fonts=registry();
    TextPainter metrics(fonts,"ABeeZee"); metrics.font_size(10,true);
    const auto oldAdvance=metrics.text_extends("H").x_advance;
    metrics.new_device_size(32,32); metrics.source_rgb(1,1,1); metrics.move_to(2,3); metrics.text("H");
    const auto before=metrics.prepareFrame();
    auto old=std::make_shared<const lc::rhi::CachedFrame>(frame(fonts,10));
    fonts->add("ABeeZee",FontStyle::Regular,fontBytes());
    metrics.clear(0,0,0); metrics.move_to(2,3); metrics.text("H");
    const auto after=metrics.prepareFrame();
    const bool invalidated=before.images.size()==1 && after.images.size()==1 && before.images[0]!=after.images[0];
    const auto current=frame(fonts,20);
    auto next=std::make_shared<const lc::rhi::CachedFrame>(current);
    const auto a=renderer->render(old), b=renderer->render(next), c=renderer->render(current);
    metrics.font_size(20,true);
    const auto newAdvance=metrics.text_extends("H").x_advance;
    const bool bothInk=ink(a) && anyInk(b);
    renderer->clearFrameCache();
    const auto live=renderer->imageCacheStats().live;
    std::weak_ptr<const lc::rhi::CachedFrame> oldWeak=old, newWeak=next;
    old.reset(); next.reset(); renderer.reset();
    record("reload",{{"retained-model-advance",oldAdvance},{"current-model-advance",newAdvance},
        {"current-font-revision",qint64(fonts->revision())},{"cache-invalidated-for-new-revision",invalidated},
        {"cached-uncached-equal",b.rgba==c.rgba},{"old-and-new-glyph-readback-have-ink",bothInk},
        {"settled-live-resources",int(live)+int(!oldWeak.expired())+int(!newWeak.expired())}});
}
TEST_F(RenderTextTest, TextEviction) {
    const FixtureCase fixture(contractDataset("text"),"eviction"); common(fixture);
    const auto count=integer(fixture.input("page-limit","integer","count"),1,4096);
    check(integer(fixture.input("test-page-glyph-capacity","integer","count"))==1 &&
          fixture.input("limit-kind","text","none")=="injected-renderer-policy" &&
          fixture.input("fallback-policy","text","none")=="visible-notdef" &&
          fixture.input("codepoints","integers","codepoint").toArray()==QJsonArray({72,233,128578}) &&
          fixture.input("operations","strings","none").toArray()==QJsonArray({"cache-h-and-pin-its-page",
          "render-e-acute","drain-and-release-e-acute-command","render-visible-notdef-evicting-only-unreferenced-page",
          "render-cached-and-uncached-h","readback-glyphs","drain","release-cache-and-host"}),"Unsupported eviction policy");
    lc::rhi::OffscreenOptions options;
    options.textureLimit=32; options.imageCacheEntries=count;
    renderer=lc::rhi::createOffscreenRenderer(nativeApi,options);
    auto fonts=registry();
    auto h=std::make_shared<const lc::rhi::CachedFrame>(frame(fonts,10));
    const auto first=renderer->render(h);
    const auto acute=renderer->render(frame(fonts,10,"\xC3\xA9"));
    const auto missing=renderer->render(frame(fonts,10,"\xF0\x9F\x99\x82"));
    const auto again=renderer->render(h), direct=renderer->render(h->frame());
    const auto stats=renderer->imageCacheStats();
    const auto uploadsBefore=stats.uploads;
    renderer->render(h);
    const auto pinnedHit=renderer->imageCacheStats().uploads==uploadsBefore;
    renderer->clearFrameCache();
    const auto live=renderer->imageCacheStats().live;
    h.reset(); renderer.reset();
    record("eviction",{{"peak-live-pages",qint64(stats.peak)},{"eviction-count",qint64(stats.evictions)},
        {"pinned-page-evicted",!pinnedHit},{"cached-uncached-equal",again.rgba==direct.rgba && first.rgba==again.rgba},
        {"requested-glyphs-readback-have-ink",ink(first) && anyInk(acute) && anyInk(missing)},
        {"settled-live-resources",qint64(live)}});
}
TEST_F(RenderTextTest, TextOwnerRecreate) {
    const FixtureCase fixture(contractDataset("text"),"owner-recreate"); common(fixture);
    check(fixture.input("owners","strings","none").toArray()==QJsonArray({"device-a","device-b"}) &&
          fixture.input("owner-generations","integers","count").toArray()==QJsonArray({1,1}) &&
          integer(fixture.input("entity-id","integer","count"))==42 &&
          fixture.input("operations","strings","none").toArray()==QJsonArray({
          "render-cached-and-uncached-on-both-owners","drain-both","destroy-owner-a","readback-surviving-owner-b",
          "recreate-owner-a-generation-2","reupload-font-pages-on-a","readback-recreated-a-and-surviving-b",
          "drain","close-both"}),"Unsupported owner fixture");
    int generationA=1, generationB=1;
    auto cached=std::make_shared<const lc::rhi::CachedFrame>(frame(registry(),10));
    auto other=lc::rhi::createOffscreenRenderer(nativeApi);
    const auto a=renderer->render(cached), b=other->render(cached);
    renderer.reset();
    const auto survivor=other->render(cached);
    renderer=lc::rhi::createOffscreenRenderer(nativeApi);
    ++generationA;
    const auto recreated=renderer->render(cached);
    const auto uncached=renderer->render(cached->frame());
    const bool separate=renderer->imageCacheStats().uploads>0 && other->imageCacheStats().uploads>0;
    renderer->clearFrameCache(); other->clearFrameCache();
    const auto live=renderer->imageCacheStats().live+other->imageCacheStats().live;
    renderer.reset(); other.reset(); cached.reset();
    record("owner-recreate",{{"recreated-owner-generation",generationA},{"unaffected-owner-generation",generationB},
        {"survivor-readback-unchanged",b.rgba==survivor.rgba && a.rgba==b.rgba},
        {"recreated-cached-uncached-equal",recreated.rgba==uncached.rgba},
        {"cross-device-resource-sharing",!separate},{"settled-live-resources",qint64(live)},{"glyph-readback-has-ink",ink(recreated)}});
}
TEST_F(RenderTextTest, MtextOrdinary) {
    const FixtureCase c(contractDataset("mtext"),"ordinary");
    check(c.input("font-asset","asset","none")=="abeezee" &&
          c.input("coordinate-system","text","none")=="model-y-up","Unsupported multiline fixture");
    const auto value=c.input("text","text","none").toString().toUtf8().toStdString();
    const auto baseline=c.input("baseline","vec2","model").toArray();
    const double size=c.input("font-size","number","model").toDouble();
    const double height=c.input("line-height","number","model").toDouble();
    FontFace face(fontBytes(),size,1024,4u*1024u*1024u);
    const auto layout=face.layoutLines(value,height);
    QJsonArray baselines,advances;
    for (std::size_t i=0;i<layout.lineWidths.size();++i) {
        baselines.append(QJsonArray({baseline[0].toDouble(),baseline[1].toDouble()-i*layout.lineHeight}));
        advances.append(layout.lineWidths[i]);
    }
    // Verify the production text painter emits visible content on both lines.
    TextPainter painter(registry(),"ABeeZee");
    painter.new_device_size(32,48); painter.clear(0,0,0); painter.translate(0,48);
    painter.font_size(size,false); painter.lineHeight(height); painter.source_rgb(1,1,1); painter.move_to(2,15);
    painter.text(value.c_str());
    const auto image=renderer->render(painter.prepareFrame());
    bool upper=false, lower=false;
    for (int y=0;y<image.height;++y) for (int x=0;x<image.width;++x) {
        const auto i=(std::size_t(y)*image.width+x)*4;
        if (image.rgba[i]>32 && image.rgba[i+1]>32 && image.rgba[i+2]>32) {
            upper |= y<33; lower |= y>=33;
        }
    }
    check(upper && lower,"Multiline text did not render both lines");
    record("mtext-ordinary",{{"line-count",int(layout.lineWidths.size())},{"baselines",baselines},{"line-advances",advances}});
}
TEST_F(RenderTextTest, MtextEmpty) {
    const FixtureCase c(contractDataset("mtext"),"empty");
    check(c.input("font-asset","asset","none")=="abeezee","Unsupported font asset");
    TextPainter painter(registry(),"ABeeZee");
    painter.new_device_size(32,32); painter.font_size(10,true); painter.move_to(0,0);
    const auto value=c.input("text","text","none").toString().toUtf8();
    painter.text(value.constData());
    record("mtext-empty",{{"draw-count",int(painter.prepareFrame().draws.size())}});
}
TEST_F(RenderTextTest, MtextLimit) {
    const FixtureCase c(contractDataset("mtext"),"limit");
    const auto limit=integer(c.input("limit","integer","count"),1);
    const auto requested=integer(c.input("requested","integer","count"),1);
    std::string diagnostic; int accepted=0;
    try {
        FontFace face(fontBytes(),10,128,16384);
        face.layoutLines(std::string(requested-1,'\n'),0,limit); ++accepted;
    } catch (const std::invalid_argument& e) { diagnostic=e.what(); }
    record("mtext-limit",{{"diagnostic",QString::fromStdString(diagnostic)},{"accepted-output-count",accepted}});
}
}
