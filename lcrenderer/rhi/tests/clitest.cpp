#include "nativefixture.h"
#include "buildidentity.h"
#include <QProcess>
#include <QTemporaryDir>
#include <QUrl>
#include <iostream>

namespace {
using namespace lc::rhi::test;

// Exercise the production CLI in a separate process. Failed invocations must
// leave no output behind.
void runCliCase(const char* dataset, const char* variant, const lc::rhi::DeviceInfo& deviceInfo) {
    const FixtureCase c(contractDataset(dataset),variant);
    QFile cli(QString::fromUtf8(LC_RENDERER_CLI_PATH));
    check(cli.open(QIODevice::ReadOnly),"Missing production CLI");
    QCryptographicHash cliHash(QCryptographicHash::Sha256);
    check(cliHash.addData(&cli),"Cannot hash production CLI");
    ::testing::Test::RecordProperty("r4_cli_path",QFileInfo(cli).canonicalFilePath().toStdString());
    ::testing::Test::RecordProperty("r4_cli_sha256",cliHash.result().toHex().toStdString());
    const bool python=std::string(dataset)!="cli-lua";
    const bool disabled=std::string(dataset)=="cli-python-disabled";
    const std::string v=variant;
    if (v=="ordinary" && !disabled) c.keys({"language","script","globals","size","file-name"});
    else if (v=="empty" && !disabled) c.keys({"language","script","size"});
    else if (disabled && v=="limit") c.keys({"language","script-byte-limit","requested-bytes"});
    else if (disabled) c.keys({"language","script"});
    else if (v=="limit") c.keys({"size"});
    else c.keys({"script"});
    if (disabled || v=="ordinary" || v=="empty")
        check(c.input("language","text","none")== (python ? "python" : "lua"),"Wrong CLI language");
    if (v=="ordinary" && !disabled)
        check(c.input("globals","strings","none").toArray()==QJsonArray{"lc","document"},"Wrong CLI globals");
    QTemporaryDir dir;
    check(dir.isValid(),"Cannot create CLI fixture directory");
    const auto script=dir.filePath(python ? "fixture.py" : "fixture.lua");
    const auto output=dir.filePath(v=="ordinary" && !disabled ?
        c.input("file-name","text","none").toString() : QStringLiteral("output.tga"));
    const auto report=dir.filePath("report.json");
    QByteArray code;
    if (v=="ordinary" || v=="empty" || v=="script-error")
        code=c.input("script","text","none").toString().toUtf8();
    else if (disabled) {
        const int limit=integer(c.input("script-byte-limit","integer","byte"));
        const int requested=integer(c.input("requested-bytes","integer","byte"));
        check(requested>limit && requested<=1024,"Invalid CLI script limit fixture");
        code=QByteArray(requested,'x');
    }
    if (v=="empty") check(code.isEmpty(),"CLI empty fixture contains code");
    QFile input(script);
    check(input.open(QIODevice::WriteOnly) && input.write(code)==code.size(),"Cannot write CLI fixture");
    input.close();
    int width=257,height=193;
    if (v!="script-error" && !disabled) {
        const auto size=c.input("size","integers","physical-pixel").toArray();
        check(size.size()==2,"Invalid CLI dimensions");
        width=integer(size[0]); height=integer(size[1]);
    }
    QProcess process;
    if (disabled || v=="limit") {
        auto environment=QProcessEnvironment::systemEnvironment();
        environment.insert("QT_QPA_PLATFORM","invalid-renderer-fixture");
        process.setProcessEnvironment(environment);
    }
    QStringList args{"--renderer="+QString::fromLatin1(apiName),"--renderer-report",report,
        "-i",QUrl::fromLocalFile(script).toString(QUrl::FullyEncoded),"-w",QString::number(width),
        "-h",QString::number(height),"-t","tga","-o",output};
    process.start(QString::fromUtf8(LC_RENDERER_CLI_PATH),args);
    check(process.waitForStarted(30000) && process.waitForFinished(300000),"CLI did not finish");
    const auto outputLog=process.readAllStandardOutput();
    const auto error=process.readAllStandardError();
    // The supervisor must see validation-layer messages from the child too.
    if (!outputLog.isEmpty()) std::cout.write(outputLog.constData(),outputLog.size());
    if (!error.isEmpty()) std::cerr.write(error.constData(),error.size());
    check(process.exitStatus()==QProcess::NormalExit,"CLI crashed");
    QJsonObject observed;
    if (disabled || v=="limit" || v=="script-error") {
        const bool diagnosed=disabled ? error.contains("Python scripting was not compiled in") :
            v=="limit" ? error.contains("Invalid TGA image dimensions") :
            error.contains("renderer-fixture-error");
        check(diagnosed && process.exitCode()==(disabled || v=="limit" ? 1 : 2),"Wrong CLI failure");
        check(!QFileInfo::exists(output) && !QFileInfo::exists(report),"Failed CLI produced output");
        observed.insert("diagnostic",disabled ? "python-unavailable" : v=="limit" ? "invalid-output-size" : "script-error");
        observed.insert("accepted-output-count",0);
        if (disabled) {
            observed.insert("exit-code",process.exitCode());
            // An invalid QPA proves rejection precedes GUI/renderer initialization.
            observed.insert("renderer-initialization-count",0);
        }
    } else {
        check(process.exitCode()==0,"CLI rendering failed");
        QFile file(output), receipt(report);
        check(file.open(QIODevice::ReadOnly) && receipt.open(QIODevice::ReadOnly),"Missing CLI output/report");
        const auto bytes=file.readAll();
        check(bytes.size()==18+width*height*3 && uchar(bytes[2])==2 && uchar(bytes[16])==24 && uchar(bytes[17])==0,
              "Invalid CLI TGA");
        const int w=uchar(bytes[12])+(uchar(bytes[13])<<8), h=uchar(bytes[14])+(uchar(bytes[15])<<8);
        const auto data=QJsonDocument::fromJson(receipt.readAll()).object();
        const auto device=data.value("device").toObject();
        check(data.value("kind")=="cli-smoke" && device==lc::rhi::deviceIdentity(deviceInfo) &&
              data.value("build").toObject()==lc::rhi::buildIdentity(),
              "Wrong CLI renderer");
        const auto model=data.value("model").toObject();
        observed.insert("exit-code",process.exitCode());
        if (v=="empty") observed.insert("document-entity-count",model.value("entityCount"));
        else {
            check(w==width && h==height,"Wrong CLI image dimensions");
            double count=0, sx=0, sy=0, sxy=0;
            for (int y=0;y<h;++y) for (int x=0;x<w;++x) {
                const qsizetype i=18+3*(y*w+x);
                if (uchar(bytes[i+2])<=180 || uchar(bytes[i+2])<=uchar(bytes[i])+50) continue;
                const int topY=h-1-y; // TGA stores rows from the bottom.
                ++count; sx+=x; sy+=topY; sxy+=x*topY;
            }
            check(count>1 && sxy/count-(sx/count)*(sy/count)<0,
                  "CLI output has missing or vertically inverted fixture geometry");
            observed.insert("line-endpoint",model.value("lineEndpoint"));
            observed.insert("encoded-size",QJsonArray{w,h});
            observed.insert("origin",uchar(bytes[17])==0 ? "top-left" : "unknown");
            observed.insert("widgets-loaded",data.value("widgetsLoaded"));
        }
    }
    ::testing::Test::RecordProperty("r4_case",std::string(dataset)+"."+variant);
    ::testing::Test::RecordProperty("r4_observations",QJsonDocument(observed).toJson(QJsonDocument::Compact).toStdString());
}
}

using RenderCliTest = lc::rhi::test::RenderBuildTest;
#define CLI_CASE(name, dataset, variant) TEST_F(RenderCliTest, name) { runCliCase(dataset, variant, info); }
CLI_CASE(CliLuaOrdinary,"cli-lua","ordinary")
CLI_CASE(CliLuaEmpty,"cli-lua","empty")
CLI_CASE(CliLuaLimit,"cli-lua","limit")
CLI_CASE(CliLuaScriptError,"cli-lua","script-error")
#ifdef LC_RENDERER_CLI_PYTHON
CLI_CASE(CliPythonOrdinary,"cli-python","ordinary")
CLI_CASE(CliPythonEmpty,"cli-python","empty")
CLI_CASE(CliPythonLimit,"cli-python","limit")
CLI_CASE(CliPythonScriptError,"cli-python","script-error")
#else
CLI_CASE(PythonDisabledOrdinary,"cli-python-disabled","ordinary")
CLI_CASE(PythonDisabledEmpty,"cli-python-disabled","empty")
CLI_CASE(PythonDisabledLimit,"cli-python-disabled","limit")
#endif
