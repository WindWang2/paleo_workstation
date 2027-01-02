// 层：测试壳
// tst_j2_map_observation_pi_wire — J2 生产真链端到端验证：
//   bundled Pi (node.exe) → PiChatBridge → AiChatController::dispatchTurnTool
//   → AiChatToolRunner → AgentMapObservationAdapter → paleo.tool-result.v1 信封
//   → read_result 分页续读（不重执行业务查询），并支持 PALEO_J2_GUI_EVIDENCE_DIR 真窗口截图。
#include <QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMainWindow>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTreeView>
#include <QVBoxLayout>

#include "../src/ai/chat/domaintools.h"
#include "../src/app/agentmapobservationwiring.h"
#include "../src/catalog/datacatalog.h"
#include "../src/metadata/layermanifest.h"
#include "../src/qgis/qgiscanvascontroller.h"
#include "../src/qgis/qgislayerservice.h"
#include "../src/qgis/qgisprojectservice.h"
#include "../src/services/hostcallcontext.h"
#include "../src/services/paleotaskservice.h"
#include "../src/services/piruntime.h"
#include "../src/workflow/aichatcontroller.h"
#include "../src/workflow/aichattoolrunner.h"
#include "../src/workflow/capabilityhost.h"

#include <qgsapplication.h>
#include <qgscoordinatereferencesystem.h>
#include <qgslayertreemodel.h>
#include <qgsmapcanvas.h>
#include <qgsproject.h>
#include <qgsvectorlayer.h>

#include <gdal.h>
#include <ogr_api.h>
#include <ogr_srs_api.h>

using namespace paleo;

namespace {

QByteArray sseToolCallsFrame(const QVector<QPair<QString, QString>> &calls) {
  QJsonArray callsJson;
  for (int i = 0; i < calls.size(); ++i) {
    callsJson.append(QJsonObject{
        {QStringLiteral("index"), i},
        {QStringLiteral("id"), QStringLiteral("tc_%1_%2").arg(calls.size()).arg(i)},
        {QStringLiteral("type"), QStringLiteral("function")},
        {QStringLiteral("function"),
         QJsonObject{{QStringLiteral("name"), calls[i].first},
                     {QStringLiteral("arguments"), calls[i].second}}},
    });
  }
  const QJsonObject delta{
      {QStringLiteral("tool_calls"), callsJson},
  };
  const QJsonObject chunk1{
      {QStringLiteral("choices"),
       QJsonArray{QJsonObject{{QStringLiteral("index"), 0},
                              {QStringLiteral("delta"), delta}}}},
  };
  const QJsonObject chunk2{
      {QStringLiteral("choices"),
       QJsonArray{QJsonObject{{QStringLiteral("index"), 0},
                              {QStringLiteral("delta"), QJsonObject{}},
                              {QStringLiteral("finish_reason"), QStringLiteral("tool_calls")}}}},
  };
  QByteArray body;
  body += "data: " + QJsonDocument(chunk1).toJson(QJsonDocument::Compact) + "\n\n";
  body += "data: " + QJsonDocument(chunk2).toJson(QJsonDocument::Compact) + "\n\n";
  body += "data: [DONE]\n\n";
  return body;
}

QByteArray sseTextFrame(const QString &text) {
  const QJsonObject chunk1{
      {QStringLiteral("choices"),
       QJsonArray{QJsonObject{{QStringLiteral("index"), 0},
                              {QStringLiteral("delta"), QJsonObject{{QStringLiteral("content"), text}}}}}},
  };
  const QJsonObject chunk2{
      {QStringLiteral("choices"),
       QJsonArray{QJsonObject{{QStringLiteral("index"), 0},
                              {QStringLiteral("delta"), QJsonObject{}},
                              {QStringLiteral("finish_reason"), QStringLiteral("stop")}}}},
  };
  QByteArray body;
  body += "data: " + QJsonDocument(chunk1).toJson(QJsonDocument::Compact) + "\n\n";
  body += "data: " + QJsonDocument(chunk2).toJson(QJsonDocument::Compact) + "\n\n";
  body += "data: [DONE]\n\n";
  return body;
}

class LoopbackLlmServer : public QTcpServer {
  Q_OBJECT
public:
  QList<QJsonObject> capturedRequests;
  QVector<QVector<QPair<QString, QString>>> scriptedRounds;
  QString finalText = QStringLiteral("J2 observation verified cleanly.");

  bool start() {
    connect(this, &QTcpServer::newConnection, this, &LoopbackLlmServer::onConn);
    return listen(QHostAddress::LocalHost, 0);
  }
  QUrl endpoint() const {
    return QUrl(QStringLiteral("http://127.0.0.1:%1/v1").arg(serverPort()));
  }

private slots:
  void onConn() {
    while (QTcpSocket *sock = nextPendingConnection()) {
      auto buf = std::make_shared<QByteArray>();
      connect(sock, &QTcpSocket::readyRead, this, [this, sock, buf]() {
        buf->append(sock->readAll());
        const int sep = buf->indexOf("\r\n\r\n");
        if (sep < 0)
          return;
        const QByteArray head = buf->left(sep);
        int contentLen = 0;
        for (const QByteArray &line : head.split('\n')) {
          if (line.toLower().startsWith("content-length:"))
            contentLen = line.mid(15).trimmed().toInt();
        }
        if (buf->size() < sep + 4 + contentLen)
          return;
        const QByteArray body = buf->mid(sep + 4, contentLen);
        capturedRequests.append(QJsonDocument::fromJson(body).object());

        QByteArray sse;
        if (m_round < scriptedRounds.size()) {
          sse = sseToolCallsFrame(scriptedRounds[m_round]);
        } else {
          sse = sseTextFrame(finalText);
        }
        ++m_round;

        QByteArray resp;
        resp += "HTTP/1.1 200 OK\r\n";
        resp += "Content-Type: text/event-stream\r\n";
        resp += "Cache-Control: no-cache\r\n";
        resp += "Connection: close\r\n";
        resp += "\r\n";
        resp += sse;
        sock->write(resp);
        sock->disconnectFromHost();
      });
    }
  }

private:
  int m_round = 0;
};

bool buildFixtures(const QTemporaryDir &root, QString *outGpkg, QString *outTif) {
  *outGpkg = root.filePath(QStringLiteral("pi_wells.gpkg"));
  GDALDriverH gdrv = GDALGetDriverByName("GPKG");
  if (!gdrv) return false;
  GDALDatasetH gds = GDALCreate(gdrv, outGpkg->toUtf8().constData(), 0, 0, 0, GDT_Unknown, nullptr);
  if (!gds) return false;
  OGRSpatialReferenceH srs = OSRNewSpatialReference(nullptr);
  OSRSetFromUserInput(srs, "EPSG:32650");
  OGRLayerH lyr = GDALDatasetCreateLayer(gds, "wells", srs, wkbPolygon, nullptr);
  OSRDestroySpatialReference(srs);
  OGRFieldDefnH fUid = OGR_Fld_Create("paleo_feature_uid", OFTString);
  OGRFieldDefnH fName = OGR_Fld_Create("facies", OFTString);
  OGR_L_CreateField(lyr, fUid, TRUE);
  OGR_L_CreateField(lyr, fName, TRUE);
  OGR_Fld_Destroy(fUid);
  OGR_Fld_Destroy(fName);
  OGRFeatureDefnH defn = OGR_L_GetLayerDefn(lyr);
  for (int i = 0; i < 3; ++i) {
    OGRFeatureH f = OGR_F_Create(defn);
    OGR_F_SetFieldString(f, 0, QStringLiteral("facies-patch-%1").arg(i + 1).toUtf8().constData());
    OGR_F_SetFieldString(f, 1, QStringLiteral("Fluvial-%1").arg(i + 1).toUtf8().constData());
    const double cx = 500100.0 + i * 200.0;
    const double cy = 3900100.0 + i * 200.0;
    OGRGeometryH poly = OGR_G_CreateGeometry(wkbPolygon);
    OGRGeometryH ring = OGR_G_CreateGeometry(wkbLinearRing);
    OGR_G_AddPoint_2D(ring, cx - 60, cy - 60);
    OGR_G_AddPoint_2D(ring, cx + 60, cy - 60);
    OGR_G_AddPoint_2D(ring, cx + 60, cy + 60);
    OGR_G_AddPoint_2D(ring, cx - 60, cy + 60);
    OGR_G_AddPoint_2D(ring, cx - 60, cy - 60);
    OGR_G_AddGeometryDirectly(poly, ring);
    OGR_F_SetGeometryDirectly(f, poly);
    OGR_L_CreateFeature(lyr, f);
    OGR_F_Destroy(f);
  }
  GDALClose(gds);

  *outTif = root.filePath(QStringLiteral("pi_amp.tif"));
  GDALDriverH tdrv = GDALGetDriverByName("GTiff");
  GDALDatasetH tds = GDALCreate(tdrv, outTif->toUtf8().constData(), 6, 6, 1, GDT_Float64, nullptr);
  if (!tds) return false;
  const QgsCoordinateReferenceSystem crs(QStringLiteral("EPSG:32650"));
  GDALSetProjection(tds, crs.toWkt(Qgis::CrsWktVariant::Preferred).toUtf8().constData());
  double gt[6] = {500000.0, 100.0, 0.0, 3900600.0, 0.0, -100.0};
  GDALSetGeoTransform(tds, gt);
  double pix[36];
  for (int i = 0; i < 36; ++i) pix[i] = 100.0 + i * 2.5;
  GDALRasterIO(GDALGetRasterBand(tds, 1), GF_Write, 0, 0, 6, 6, pix, 6, 6, GDT_Float64, 0, 0);
  GDALClose(tds);
  return true;
}

QJsonObject runRunnerSync(AiChatToolRunner &runner, const QString &id, const QString &tool,
                          const QJsonObject &args, qsizetype quotaBytes, bool *ok) {
  QSignalSpy done(&runner, &AiChatToolRunner::toolFinished);
  runner.run({id, tool, QString::fromUtf8(QJsonDocument(args).toJson(QJsonDocument::Compact))}, quotaBytes);
  if (!done.wait(15000)) {
    *ok = false;
    return {};
  }
  *ok = done.first()[1].toBool();
  return QJsonDocument::fromJson(done.first()[2].toString().toUtf8()).object();
}

} // namespace

class TestJ2MapObservationPiWire : public QObject {
  Q_OBJECT
private slots:
  void bundledPiRealEndToEndRoundtripAndResultEnvelope();
};

void TestJ2MapObservationPiWire::bundledPiRealEndToEndRoundtripAndResultEnvelope() {
  const paleo::pi::RuntimeConfig piCfg = paleo::pi::bundledRuntime();
  if (!piCfg.enabled) {
#if defined(PALEO_TEST_PI_NATIVE) && PALEO_TEST_PI_NATIVE
    QFAIL("PALEO_TEST_PI_NATIVE=ON 模式下 bundled Pi 运行时不可用");
#else
    QSKIP("当前构建未配置 bundled Pi 运行时");
#endif
  }

  QTemporaryDir root;
  QVERIFY(root.isValid());
  QString gpkgPath, tifPath;
  QVERIFY(buildFixtures(root, &gpkgPath, &tifPath));

  QgisProjectService projectSvc;
  QString err;
  QVERIFY(projectSvc.createProject(root.filePath(QStringLiteral("proj.qgz"))));
  LayerManifest manifest(root.filePath(QStringLiteral("metadata/project.sqlite")));
  QVERIFY(manifest.open(&err));
  QgisLayerService layerSvc(&projectSvc, &manifest);
  QgisCanvasController canvasCtl(&projectSvc);
  PaleoTaskService taskSvc;
  DataCatalog catalog;
  QVERIFY(catalog.open(root.path(), &err));

  QVERIFY(layerSvc.declare({QStringLiteral("pi-vec"), QStringLiteral("D61"), QStringLiteral("vector"), gpkgPath}, &err));
  QVERIFY(layerSvc.instantiate(QStringLiteral("pi-vec"), &err));
  QVERIFY(layerSvc.declare({QStringLiteral("pi-ras"), QStringLiteral("D61"), QStringLiteral("raster"), tifPath}, &err));
  QVERIFY(layerSvc.instantiate(QStringLiteral("pi-ras"), &err));

  capability::CapabilityHost host;
  capability::HostBinding binding;
  binding.context.open = true;
  binding.context.documentId = QStringLiteral("doc-pi-j2");
  binding.context.epoch = 1;
  binding.context.readOnly = true;
  binding.context.allowedEffects = host::Read | host::ExternalTransfer;
  binding.projectDir = root.path();
  binding.catalog = &catalog;
  host.setBindingProvider([binding]() { return binding; });

  LoopbackLlmServer server;
  QVERIFY(server.start());
  server.scriptedRounds = {
      {{QStringLiteral("paleo.select_tools"),
        QStringLiteral(R"({"mode":"add","tools":["paleo.map_observation_schema","paleo.map_identify_features","paleo.map_feature_get","paleo.map_sample_raster"]})")}},
      {{QStringLiteral("paleo.map_observation_schema"), QStringLiteral(R"({"layer_id":"pi-vec"})")}},
      {{QStringLiteral("paleo.map_identify_features"),
        QStringLiteral(R"({"layer_id":"pi-vec","mode":"point","crs":"EPSG:32650","point":{"x":500100,"y":3900100},"tolerance_meters":25})")}},
      {{QStringLiteral("paleo.map_feature_get"),
        QStringLiteral(R"({"layer_id":"pi-vec","feature_uid":"facies-patch-1"})")}},
      {{QStringLiteral("paleo.map_sample_raster"),
        QStringLiteral(R"({"layer_id":"pi-ras","bands":[1],"crs":"EPSG:32650","points":[{"x":500150,"y":3900450}]})")},
       {QStringLiteral("paleo.map_sample_raster"),
        QStringLiteral(R"({"layer_id":"pi-ras","bands":[1],"crs":"EPSG:32650","points":[{"x":500150,"y":3900450}],"method":"bilinear"})")}},
  };

  AiChatController controller;
  controller.setPiRuntime(piCfg);
  LlmConfig lcfg;
  lcfg.endpoint = server.endpoint();
  lcfg.model = QStringLiteral("gpt-4o-mini");
  lcfg.apiKey = QByteArrayLiteral("test-key");
  lcfg.allowInsecureHttp = true;
  lcfg.stream = true;
  controller.setConfig(lcfg);

  AiChatToolContext ctx;
  ctx.capabilityHost = &host;
  ctx.requireCapabilityHost = true;
  ctx.documentId = QStringLiteral("doc-pi-j2");
  ctx.documentEpoch = 1;
  ctx.projectDir = root.path();
  ctx.catalog = &catalog;
  controller.toolRunner()->setTaskService(&taskSvc);
  controller.toolRunner()->setContext(ctx);
  installAgentMapObservation(controller.toolRunner(), &projectSvc, &layerSvc, &canvasCtl, &taskSvc, &controller);

  QSignalSpy toolResults(&controller, &AiChatController::toolResultReady);
  QSignalSpy streamingDone(&controller, &AiChatController::streamingChanged);

  controller.sendUserText(QStringLiteral("请通过 J2 观测图斑并采样栅格。"));
  QTRY_VERIFY_WITH_TIMEOUT(!controller.streaming(), 30000);

  QCOMPARE(toolResults.size(), 6);
  QCOMPARE(toolResults[0][1].toBool(), true);  // select_tools
  QCOMPARE(toolResults[1][1].toBool(), true);  // schema
  QCOMPARE(toolResults[2][1].toBool(), true);  // identify
  QCOMPARE(toolResults[3][1].toBool(), true);  // feature_get
  QCOMPARE(toolResults[4][1].toBool(), true);  // sample_raster
  QCOMPARE(toolResults[5][1].toBool(), false); // bilinear rejected

  // 验证模型最后一次 HTTP 请求收到的 role=tool 均符合 paleo.tool-result.v1 信封
  const QJsonArray sentMsgs = server.capturedRequests.last().value(QStringLiteral("messages")).toArray();
  int toolMsgs = 0;
  for (const QJsonValue &mv : sentMsgs) {
    const QJsonObject m = mv.toObject();
    if (m.value(QStringLiteral("role")).toString() == QLatin1String("tool")) {
      const QJsonObject env = QJsonDocument::fromJson(m.value(QStringLiteral("content")).toString().toUtf8()).object();
      QCOMPARE(env.value(QStringLiteral("contractVersion")).toString(), QStringLiteral("paleo.tool-result.v1"));
      if (toolMsgs == 0) {
        QCOMPARE(env.value(QStringLiteral("payloadContract")).toString(), QStringLiteral("paleo.tool-selection.v1"));
        QCOMPARE(env.value(QStringLiteral("status")).toString(), QStringLiteral("succeeded"));
      } else if (toolMsgs < 5) {
        QCOMPARE(env.value(QStringLiteral("payloadContract")).toString(), QStringLiteral("paleo.map-observation.v1"));
        QCOMPARE(env.value(QStringLiteral("status")).toString(), QStringLiteral("succeeded"));
      } else {
        QCOMPARE(env.value(QStringLiteral("status")).toString(), QStringLiteral("failed"));
        QCOMPARE(env.value(QStringLiteral("code")).toString(), QStringLiteral("unsupported_sampling_method"));
        QCOMPARE(env.value(QStringLiteral("data")).toObject().value(QStringLiteral("field")).toString(),
                 QStringLiteral("method"));
      }
      ++toolMsgs;
    }
  }
  QCOMPARE(toolMsgs, 6);

  // H7 result_ref 分页续读：小配额截断出 resultRefs[0].ref 后，调用 paleo.read_result 读取首页并证明不重执行观测任务
  bool smallOk = false;
  const QJsonObject bigRaw = runRunnerSync(
      *controller.toolRunner(), QStringLiteral("q-1"), QStringLiteral("paleo.map_identify_features"),
      {{QStringLiteral("layer_id"), QStringLiteral("pi-vec")},
       {QStringLiteral("mode"), QStringLiteral("bbox")},
       {QStringLiteral("crs"), QStringLiteral("EPSG:32650")},
       {QStringLiteral("bbox"), QJsonObject{{QStringLiteral("xmin"), 499000}, {QStringLiteral("ymin"), 3899000}, {QStringLiteral("xmax"), 501000}, {QStringLiteral("ymax"), 3901000}}},
       {QStringLiteral("include_geometry"), true}},
      1024, &smallOk);
  QVERIFY(smallOk);
  controller.toolRunner()->setResultSession(QStringLiteral("sess-pi-j2"));
  const QJsonObject envObj = controller.toolRunner()->modelResult(
      {QStringLiteral("q-1"), QStringLiteral("paleo.map_identify_features"), QString{}},
      QString::fromUtf8(QJsonDocument(bigRaw).toJson(QJsonDocument::Compact)), true, 1024);
  QCOMPARE(envObj.value(QStringLiteral("contractVersion")).toString(), QStringLiteral("paleo.tool-result.v1"));
  QCOMPARE(envObj.value(QStringLiteral("payloadContract")).toString(), QStringLiteral("paleo.map-observation.v1"));
  const QJsonArray refs = envObj.value(QStringLiteral("resultRefs")).toArray();
  QVERIFY(!refs.isEmpty());
  const QString refId = refs.first().toObject().value(QStringLiteral("ref")).toString();
  QVERIFY(!refId.isEmpty());

  QSignalSpy obsTaskSpy(&taskSvc, &PaleoTaskService::taskAdded);
  bool readOk = false;
  const QJsonObject readPage = runRunnerSync(
      *controller.toolRunner(), QStringLiteral("r-1"), QStringLiteral("paleo.read_result"),
      {{QStringLiteral("result_ref"), refId}, {QStringLiteral("max_bytes"), 2048}},
      4096, &readOk);
  QVERIFY(readOk);
  QCOMPARE(readPage.value(QStringLiteral("code")).toString(), QStringLiteral("ok"));
  QCOMPARE(obsTaskSpy.count(), 0);
}

void guiEvidenceScenario() {
  const QString dir = qEnvironmentVariable("PALEO_J2_GUI_EVIDENCE_DIR");
  QDir().mkpath(dir);

  QTemporaryDir root;
  QString gpkgPath, tifPath;
  if (!root.isValid() || !buildFixtures(root, &gpkgPath, &tifPath))
    return;

  QgisProjectService projectSvc;
  QString err;
  projectSvc.createProject(root.filePath(QStringLiteral("gui.qgz")));
  LayerManifest manifest(root.filePath(QStringLiteral("metadata/project.sqlite")));
  manifest.open(&err);
  QgisLayerService layerSvc(&projectSvc, &manifest);
  QgisCanvasController canvasCtl(&projectSvc);
  PaleoTaskService taskSvc;
  DataCatalog catalog;
  catalog.open(root.path(), &err);

  layerSvc.declare({QStringLiteral("gui-ras"), QStringLiteral("D61"), QStringLiteral("raster"), tifPath}, &err);
  layerSvc.instantiate(QStringLiteral("gui-ras"), &err);
  layerSvc.declare({QStringLiteral("gui-vec"), QStringLiteral("D61"), QStringLiteral("vector"), gpkgPath}, &err);
  layerSvc.instantiate(QStringLiteral("gui-vec"), &err);

  QMainWindow win;
  win.resize(1120, 720);
  win.setWindowTitle(QStringLiteral("J2 Managed Map Observation Evidence"));
  auto *central = new QWidget(&win);
  auto *layout = new QVBoxLayout(central);
  QgsMapCanvas *canvas = canvasCtl.canvas();
  canvas->setDestinationCrs(QgsCoordinateReferenceSystem(QStringLiteral("EPSG:32650")));
  canvas->setLayers({layerSvc.layer(QStringLiteral("gui-vec")), layerSvc.layer(QStringLiteral("gui-ras"))});
  canvas->setExtent(QgsRectangle(499950.0, 3899950.0, 500650.0, 3900650.0));
  auto *tree = new QTreeView(central);
  auto *model = new QgsLayerTreeModel(projectSvc.project()->layerTreeRoot(), tree);
  tree->setModel(model);
  tree->setMaximumHeight(160);
  auto *status = new QLabel(QStringLiteral("Ready"), central);
  status->setWordWrap(true);
  layout->addWidget(canvas, 1);
  layout->addWidget(tree);
  layout->addWidget(status);
  win.setCentralWidget(central);
  win.show();

  capability::CapabilityHost host;
  capability::HostBinding binding;
  binding.context.open = true;
  binding.context.documentId = QStringLiteral("doc-gui");
  binding.context.epoch = 1;
  binding.context.readOnly = true;
  binding.context.allowedEffects = host::Read | host::ExternalTransfer;
  binding.projectDir = root.path();
  binding.catalog = &catalog;
  host.setBindingProvider([binding]() { return binding; });

  AiChatController controller;
  AiChatToolContext ctx;
  ctx.capabilityHost = &host;
  ctx.requireCapabilityHost = true;
  ctx.documentId = QStringLiteral("doc-gui");
  ctx.documentEpoch = 1;
  ctx.projectDir = root.path();
  ctx.catalog = &catalog;
  controller.toolRunner()->setTaskService(&taskSvc);
  controller.toolRunner()->setContext(ctx);
  installAgentMapObservation(controller.toolRunner(), &projectSvc, &layerSvc, &canvasCtl, &taskSvc, &controller);

  auto settle = [] {
    for (int i = 0; i < 40; ++i)
      QCoreApplication::processEvents(QEventLoop::AllEvents, 40);
  };
  auto shoot = [&](const char *name) {
    canvas->waitWhileRendering();
    settle();
    win.grab().save(dir + QLatin1Char('/') + QLatin1String(name) + QStringLiteral(".png"));
  };
  auto runAndShow = [&](const QString &tool, const QJsonObject &args) {
    bool ok = false;
    const QJsonObject res = runRunnerSync(*controller.toolRunner(), QStringLiteral("gui-1"), tool, args, 16384, &ok);
    status->setText(QStringLiteral("%1 (%2) -> %3")
                        .arg(tool, ok ? QStringLiteral("OK") : QStringLiteral("REJECTED"),
                             QString::fromUtf8(QJsonDocument(res).toJson(QJsonDocument::Compact)).left(320)));
  };

  shoot("01_initial_map_and_layers");
  runAndShow(QStringLiteral("paleo.map_identify_features"),
             {{QStringLiteral("layer_id"), QStringLiteral("gui-vec")},
              {QStringLiteral("mode"), QStringLiteral("current_viewport")}});
  shoot("02_identify_current_viewport");
  runAndShow(QStringLiteral("paleo.map_sample_raster"),
             {{QStringLiteral("layer_id"), QStringLiteral("gui-ras")},
              {QStringLiteral("bands"), QJsonArray{1}},
              {QStringLiteral("crs"), QStringLiteral("EPSG:32650")},
              {QStringLiteral("points"), QJsonArray{QJsonObject{{QStringLiteral("x"), 500150}, {QStringLiteral("y"), 3900450}}}}});
  shoot("03_sample_raster_nearest");
  runAndShow(QStringLiteral("paleo.map_sample_raster"),
             {{QStringLiteral("layer_id"), QStringLiteral("gui-ras")},
              {QStringLiteral("bands"), QJsonArray{1}},
              {QStringLiteral("crs"), QStringLiteral("EPSG:32650")},
              {QStringLiteral("points"), QJsonArray{QJsonObject{{QStringLiteral("x"), 500150}, {QStringLiteral("y"), 3900450}}}},
              {QStringLiteral("method"), QStringLiteral("bilinear")}});
  shoot("04_rejected_bilinear_unchanged_view");
  qInfo("J2 GUI evidence saved to %s", qPrintable(dir));
}

int main(int argc, char *argv[]) {
  QTemporaryDir profile;
  if (!profile.isValid())
    return 2;
  qputenv("QGIS_CUSTOM_CONFIG_PATH", profile.path().toUtf8());
  const bool needGui = qEnvironmentVariableIsSet("PALEO_J2_GUI_EVIDENCE_DIR");
  QgsApplication app(argc, argv, needGui);
  app.setPrefixPath(QString::fromLatin1(qgetenv("QGIS_PREFIX_PATH")), true);
  app.initQgis();
  TestJ2MapObservationPiWire tc;
  const int result = QTest::qExec(&tc, argc, argv);
  if (result == 0 && needGui)
    guiEvidenceScenario();
  app.exitQgis();
  return result;
}

#include "tst_j2_map_observation_pi_wire.moc"
