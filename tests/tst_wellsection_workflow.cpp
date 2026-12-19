#include "catalog/datacatalog.h"
#include "domain/faultset.h"
#include "domain/seismic/sgyvolume.h"
#include "domain/surveygridgeometry.h"
#include "domain/welllogfacies.h"
#include "metadata/faultsetstore.h"
#include "metadata/wellsectionstore.h"
#include "services/paleotaskservice.h"
#include "services/projectdata.h"
#include "services/wellreadiness.h"
#include "services/seismictaskservice.h"
#include "io/areamodel.h"
#include "services/seismicdataaccess.h"
#include "services/fspathutils.h"
#include "domain/seismic/sgyindexcache.h"
#include <paleo_data/service.h>
#include <QScopeGuard>
#include "workflow/sectionworkbench.h"
#include "workflow/wellfaciesworkflow.h"
#include "workflow/wellsectionexport.h"
#include "workflow/wellsectionworkflow.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTextStream>
#include <QtEndian>
#include <QtTest>
#include <cmath>
#include <cstring>
#include <memory>

namespace {

QString writeLas(const QString &path, const QString &depthUnit,
                 const QStringList &mnems, double startDepth, int rows) {
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
    return QString();
  QTextStream out(&file);
  out << "~Version Information\n";
  out << " VERS.                  2.0:   CWLS log ASCII Standard -VERSION 2.0\n";
  out << " WRAP.                   NO:   One line per depth step\n";
  out << "~Well Information Block\n";
  out << " STRT." << depthUnit << "        "
      << QString::number(startDepth, 'f', 4) << ":\n";
  out << " STOP." << depthUnit << "        "
      << QString::number(startDepth + rows - 1, 'f', 4) << ":\n";
  out << " STEP." << depthUnit << "          1.0000:\n";
  out << " NULL.        -999.2500:\n";
  out << " WELL.         TEST_WELL:\n";
  out << "~Curve Information Block\n";
  for (int c = 0; c < mnems.size(); ++c) {
    const QString unit = c == 0 ? depthUnit : QStringLiteral("GAPI");
    out << " " << mnems[c] << "." << unit << "                  :   " << mnems[c]
        << "\n";
  }
  out << "~A\n";
  for (int r = 0; r < rows; ++r) {
    out << QString::number(startDepth + r, 'f', 2);
    for (int c = 1; c < mnems.size(); ++c)
      out << " " << QString::number(10.0 * c + r, 'f', 2);
    out << "\n";
  }
  file.close();
  return path;
}

bool addEntity(DataCatalog &cat, const QString &id, const QString &name,
               bool coords, double x, double y, double td) {
  CatalogEntity e;
  e.id = id;
  e.entityType = QStringLiteral("well");
  e.name = name;
  e.hasSurface = coords;
  e.surfaceX = x;
  e.surfaceY = y;
  e.coordinateStatus = coords ? QStringLiteral("untransformed")
                              : QStringLiteral("missing");
  e.td = td;
  return cat.addEntity(e);
}

bool addFileLink(DataCatalog &cat, const QString &wellId, const QString &role,
                 const QString &assetId, const QString &path,
                 const QString &type, QString *err) {
  CatalogAsset a;
  a.id = assetId;
  a.type = type;
  a.displayName = QFileInfo(path).fileName();
  if (a.displayName.isEmpty())
    a.displayName = assetId;
  if (!cat.addAsset(a, err))
    return false;
  CatalogVersion v;
  v.id = "v-" + assetId;
  v.assetId = assetId;
  v.managed = false;
  v.path = path;
  v.stage = QStringLiteral("RAW");
  if (!cat.addVersion(v, err))
    return false;
  EntityAssetLink l;
  l.entityId = wellId;
  l.entityType = QStringLiteral("well");
  l.role = role;
  l.assetId = assetId;
  l.isPrimary = true;
  return cat.addLink(l, err);
}

bool writeText(const QString &path, const QString &text) {
  QFile f(path);
  if (!f.open(QIODevice::WriteOnly))
    return false;
  f.write(text.toUtf8());
  f.close();
  return QFile::exists(path);
}

// 三井夹具：well-1 坐标+分层+LAS(m)+TD；well-2 坐标+分层+LAS(FT)；
// well-3 无坐标+分层+LAS(未知深度单位)。
bool buildCatalog(DataCatalog &cat, const QDir &dir, QString *err) {
  if (!addEntity(cat, QStringLiteral("well-1"), QStringLiteral("A1"), true,
                 100, 0, 350) ||
      !addEntity(cat, QStringLiteral("well-2"), QStringLiteral("A2"), true,
                 200, 0, 0) ||
      !addEntity(cat, QStringLiteral("well-3"), QStringLiteral("A3"), false, 0,
                 0, 0))
    return false;
  const QString topsPath = dir.filePath(QStringLiteral("tops.dat"));
  // A1 分层故意倒序 + 一行 -99999 缺 MD。
  if (!writeText(topsPath, QStringLiteral(
                               "#WellTops File From SMI\n"
                               "#WellName    Name         MD           X            Y            Z            TVD          Time(ms)\n"
                               "A1           B            200.000      100.000      0.000        -190.000     190.000      -99999.000\n"
                               "A1           C            -99999.000   100.000      0.000        -290.000     290.000      -99999.000\n"
                               "A1           A            100.000      100.000      0.000        -90.000      90.000       -99999.000\n"
                               "A2           A            110.000      200.000      0.000        -100.000     100.000      -99999.000\n"
                               "A2           B            210.000      200.000      0.000        -200.000     200.000      -99999.000\n"
                               "A3           A            120.000      0.000        0.000        -110.000     110.000      -99999.000\n")))
    return false;
  for (const QString &id : {QStringLiteral("well-1"), QStringLiteral("well-2"),
                            QStringLiteral("well-3")})
    if (!addFileLink(cat, id, QStringLiteral("tops"),
                     QStringLiteral("ast-tops-%1").arg(id), topsPath,
                     QStringLiteral("well_stratification"), err))
      return false;
  const QString tdPath = dir.filePath(QStringLiteral("a1_td.dat"));
  if (!writeText(tdPath, QStringLiteral(
                             "#TimeDepth File From SMI\n"
                             "# Well : A1\n"
                             "#TIME            TVDSS            TVD            MD\n"
                             "100.000          -1000.000        1000.000       1000.000\n"
                             "200.000          -2000.000        2000.000       2000.000\n")))
    return false;
  // 就绪井口径（HY 验收 2026-11-01）：选井面只进「曲线+可用时深」双全的井
  //——三口装配井都补主时深表（legacy 固定列序），保持 3 井装配场景。
  for (const QString &id : {QStringLiteral("well-1"), QStringLiteral("well-2"),
                            QStringLiteral("well-3")})
    if (!addFileLink(cat, id, QStringLiteral("time_depth"),
                     QStringLiteral("ast-td-%1").arg(id), tdPath,
                     QStringLiteral("time_depth"), err))
      return false;
  const QString las1 =
      writeLas(dir.filePath(QStringLiteral("a1.las")), QStringLiteral("M"),
               {QStringLiteral("DEPT"), QStringLiteral("NGR"),
                QStringLiteral("RT")},
               500.0, 5);
  const QString las2 =
      writeLas(dir.filePath(QStringLiteral("a2.las")), QStringLiteral("FT"),
               {QStringLiteral("DEPT"), QStringLiteral("GR"),
                QStringLiteral("NPHI")},
               1000.0, 3);
  const QString las3 =
      writeLas(dir.filePath(QStringLiteral("a3.las")), QStringLiteral("QQ"),
               {QStringLiteral("DEPT"), QStringLiteral("SP")}, 300.0, 3);
  // 规范别名 METER：与 M 同为 1.0 缩放——此前 loadCurveBodies 只认 FT/F/M，
  // 该词表的 LAS 被整文件丢弃（与 sectionworkbench 接受面分裂）。
  const QString las1b =
      writeLas(dir.filePath(QStringLiteral("a1b.las")), QStringLiteral("METER"),
               {QStringLiteral("DEPT"), QStringLiteral("DEN")}, 600.0, 3);
  if (las1.isEmpty() || las2.isEmpty() || las3.isEmpty() || las1b.isEmpty())
    return false;
  return addFileLink(cat, QStringLiteral("well-1"), QStringLiteral("well_log"),
                     QStringLiteral("ast-las1"), las1,
                     QStringLiteral("well_log"), err) &&
         addFileLink(cat, QStringLiteral("well-2"), QStringLiteral("well_log"),
                     QStringLiteral("ast-las2"), las2,
                     QStringLiteral("well_log"), err) &&
         addFileLink(cat, QStringLiteral("well-3"), QStringLiteral("well_log"),
                     QStringLiteral("ast-las3"), las3,
                     QStringLiteral("well_log"), err) &&
         addFileLink(cat, QStringLiteral("well-1"), QStringLiteral("well_log"),
                     QStringLiteral("ast-las1b"), las1b,
                     QStringLiteral("well_log"), err);
}

// 4x4 合成 SEG-Y（inlines 1000-1003 / xlines 2000-2003 / 64 样点 / 2000us），
// 同 tst_sections_alignment 夹具。
bool writeSegy(const QString &path) {
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly))
    return false;
  file.write(QByteArray(3200, ' '));
  QByteArray binary(400, 0);
  auto put16 = [](QByteArray &data, int offset, qint16 value) {
    qToBigEndian(value, reinterpret_cast<uchar *>(data.data()) + offset);
  };
  auto put32 = [](QByteArray &data, int offset, qint32 value) {
    qToBigEndian(value, reinterpret_cast<uchar *>(data.data()) + offset);
  };
  put16(binary, 12, 4);
  put16(binary, 16, 2000);
  put16(binary, 20, 64);
  put16(binary, 24, 5);
  put16(binary, 54, 1);
  file.write(binary);
  for (int il = 0; il < 4; ++il)
    for (int xl = 0; xl < 4; ++xl) {
      QByteArray header(240, 0);
      put32(header, 0, il * 4 + xl + 1);
      put32(header, 188, 1000 + il);
      put32(header, 192, 2000 + xl);
      put16(header,70,1);put16(header,88,1);
      put32(header,180,xl*100);put32(header,184,il*100);
      put16(header,108,50);put16(header,116,2000);
      put16(header, 114, 64);
      file.write(header);
      QByteArray samples(64 * 4, 0);
      for (int k = 0; k < 64; ++k) {
        const float v = std::sin(k * .4f + il + xl);
        quint32 bits;
        std::memcpy(&bits, &v, 4);
        qToBigEndian(bits, reinterpret_cast<uchar *>(samples.data()) + 4 * k);
      }
      file.write(samples);
    }
  file.close();
  return QFile::exists(path);
}

SurveyGridGeometry makeGrid() {
  SurveyGridGeometry grid;
  grid.valid = true;
  grid.a = 100;
  grid.d = 100;
  grid.p1Inline = 1000;
  grid.p1Xline = 2000;
  grid.inlineMin = 1000;
  grid.inlineMax = 1003;
  grid.xlineMin = 2000;
  grid.xlineMax = 2003;
  return grid;
}

wellsection::Well sectionWell(const QString &name, double x, double y,
                              bool withTd) {
  wellsection::Well w;
  w.name = name;
  w.x = x;
  w.y = y;
  if (withTd) {
    seismic::TimeDepthModel model;
    model.setCheckshots({{1000, 100}, {2000, 200}});
    w.timeDepth = wellsection::TimeDepth{model, 0.0, QString("时深表"),QString("SRD")};
  }
  return w;
}

// 网格内坐标 ↔ (inline,xline)：x = 100*(xl-2000), y = 100*(inl-1000)。
wellsection::Well gridWell(const QString &name, int inl, int xl, bool withTd) {
  return sectionWell(name, (xl - 2000) * 100.0, (inl - 1000) * 100.0, withTd);
}

bool registerSeismic(const QString& project,const QString& file,paleo::data::DataService& service,std::string& error) {
  if(!service.createProject(paleo::area_model::directory(project).toUtf8().toStdString(),"alignment",error)||
     !service.setProjectCrs("EPSG:32650","m",error))return false;
  paleo::data::ImportReport report;if(!service.importFile(file.toUtf8().toStdString(),{},report,error))return false;
  std::vector<paleo::data::DataEntry> entries;if(!service.listData("volumes",0,entries,error)||entries.size()!=1)return false;
  paleo::data::SeismicVolume volume;paleo::data::SeismicFileInfo info;
  if(!service.readVolume(entries[0].id,volume,error)||!service.inspectSeismic(entries[0].id,info,error))return false;
  volume.geometry.coordinateSystem="EPSG:32650";volume.geometry.coordinateUnit="m";
  volume.sampling.sampleCount=info.sampleCount;volume.sampling.firstTime=info.firstTime/1000.;
  volume.sampling.sampleInterval=info.sampleInterval/1000.;volume.sampling.timeUnit="s";
  volume.sampling.timeType="TWT";volume.sampling.timeReference="SRD";
  if(!service.saveVolume(entries[0].id,volume,error))return false;
  paleo::area_model::registerProject(project,&service);return true;
}

} // namespace

class TestWellSectionWorkflow : public QObject {
  Q_OBJECT
private slots:
  // #729：剖面分层 CSV 的原子落位收口（ui 层 io/* 白名单仅 lasdoc.h，写点
  // 经功能层）。成功路径内容原样落盘；失败路径（父目录不存在）返回 false 且
  // 不留下目标文件——旧实现 QFile+Truncate 原地覆写会截断毁掉同名旧文件
  // （原子性本体由 tst_io_atomicwrite 覆盖）。
  void exportTopsCsvAtomic() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("tops.csv"));
    const QByteArray body = QByteArrayLiteral("井名,顶名,MD(m)\nW1,T1,100.0\n");
    QVERIFY(wellsection::exportTopsCsv(path, QString::fromUtf8(body)));
    // 读句柄用完即关：Windows 上开着的读句柄会让 QSaveFile 的 commit 替换
    // 撞共享冲突（tst_io_atomicwrite 的 slurp 逐次开关同此口径）。
    {
      QFile out(path);
      QVERIFY(out.open(QIODevice::ReadOnly));
      QCOMPARE(out.readAll(), body);
    }

    // 同名替换：内容整体换掉（旁写 + commit，非原地覆写）。
    const QByteArray body2 = QByteArrayLiteral("井名,顶名,MD(m)\nW1,T1,200.0\n");
    QString err2;
    QVERIFY2(wellsection::exportTopsCsv(path, QString::fromUtf8(body2), &err2),
             qPrintable(err2));
    {
      QFile out(path);
      QVERIFY(out.open(QIODevice::ReadOnly));
      QCOMPARE(out.readAll(), body2);
    }
    // 无 QSaveFile 暂存残留（commit 成功即清理）。
    QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::Hidden),
             QStringList{QStringLiteral("tops.csv")});

    // 失败路径：父目录不存在 → false + 有原因 + 无目标文件落地。
    const QString bad = dir.filePath(QStringLiteral("no_such_dir/tops.csv"));
    QString err;
    QVERIFY(!wellsection::exportTopsCsv(bad, QStringLiteral("x\n"), &err));
    QVERIFY(!err.isEmpty());
    QVERIFY(!QFile::exists(bad));
    // 空路径同样拒收（不写、不造文件）。
    QVERIFY(!wellsection::exportTopsCsv(QString(), QStringLiteral("x\n"), &err));
  }

  void unifiedCurveBodiesRequireMdAndUnits_data() {
    QTest::addColumn<QString>("format");
    QTest::addColumn<QString>("axis");
    QTest::addColumn<bool>("accepted");
    QTest::addColumn<double>("expectedDepth");
    QTest::newRow("csv-md") << QStringLiteral("csv") << QStringLiteral("MD[m]") << true << 1000.0;
    QTest::newRow("csv-feet") << QStringLiteral("csv") << QStringLiteral("MD[ft]") << true << 304.8;
    QTest::newRow("xml-md") << QStringLiteral("xml") << QStringLiteral("MD[m]") << true << 1000.0;
    QTest::newRow("csv-time") << QStringLiteral("csv") << QStringLiteral("TIME[ms]") << false << 0.0;
    QTest::newRow("csv-tvd") << QStringLiteral("csv") << QStringLiteral("TVD[m]") << false << 0.0;
    QTest::newRow("xml-depth-unknown") << QStringLiteral("xml") << QStringLiteral("深度[m]") << false << 0.0;
    QTest::newRow("csv-unit-missing") << QStringLiteral("csv") << QStringLiteral("MD") << false << 0.0;
  }
  void unifiedCurveBodiesRequireMdAndUnits() {
    QFETCH(QString, format);
    QFETCH(QString, axis);
    QFETCH(bool, accepted);
    QFETCH(double, expectedDepth);
    QTemporaryDir dir;
    DataCatalog catalog;
    QString error;
    QVERIFY(catalog.open(dir.path(), &error));
    QVERIFY(addEntity(catalog, QStringLiteral("W"), QStringLiteral("W"), true, 10, 20, 2000));
    const QString path = dir.filePath(QStringLiteral("source.") + format);
    const QString text = format == QLatin1String("xml")
        ? QStringLiteral("<Workbook xmlns=\"urn:schemas-microsoft-com:office:spreadsheet\" xmlns:ss=\"urn:schemas-microsoft-com:office:spreadsheet\"><Worksheet ss:Name=\"测井曲线-W井\"><Table><Row><Cell><Data>%1</Data></Cell><Cell><Data>GR[API]</Data></Cell></Row><Row><Cell><Data>1000</Data></Cell><Cell><Data>20</Data></Cell></Row><Row><Cell><Data>1001</Data></Cell><Cell><Data>30</Data></Cell></Row></Table></Worksheet></Workbook>").arg(axis)
        : axis + QStringLiteral(",GR[API]\n1000,20\n1001,30\n");
    QVERIFY(writeText(path, text));
    QVERIFY(addFileLink(catalog, QStringLiteral("W"), QStringLiteral("well_log"), QStringLiteral("curve"), path, QStringLiteral("well_log"), &error));
    WellSectionWorkflow workflow(&catalog);
    QSignalSpy ready(&workflow, &WellSectionWorkflow::sectionReady);
    workflow.request({QStringLiteral("W")}, {QStringLiteral("GR")});
    QCOMPARE(ready.size(), 1);
    const auto wells = ready.first().at(1).value<QVector<wellsection::Well>>();
    QCOMPARE(wells.size(), 1);
    if (accepted) {
      QCOMPARE(wells.first().curves.size(), 1);
      QVERIFY(std::abs(wells.first().curves.first().depths.first() - expectedDepth) < 1e-4);
    } else {
      QVERIFY(wells.first().curves.isEmpty());
      QVERIFY(ready.first().at(2).toStringList().join(QLatin1Char('\n')).contains(QStringLiteral("曲线未加载")));
    }
  }
  // 图片道（core 井附件 + depthMd 锚）：facade imagesFor 收录/排除面 +
  // workflow 全链（collectCoreImages 清单 → 任务线程 QImage 装载 →
  // sectionReady 带 Well::images，md 升序）。无锚/未决/坏文件如实跳过。
  void coreImageAttachmentFlow() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog cat;
    QString err;
    QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
    QVERIFY2(buildCatalog(cat, QDir(dir.path()), &err), qPrintable(err));

    // 三张 8x8 测试图（PNG，可解码），深度锚经 extra["depthMd"]。
    const auto writePng = [&dir](const QString &name, QRgb color) {
      QImage img(8, 8, QImage::Format_RGB32);
      img.fill(color);
      const QString p = dir.filePath(name);
      return img.save(p, "PNG") ? p : QString();
    };
    const QString imgDeep = writePng(QStringLiteral("core_deep.png"), qRgb(200, 30, 30));
    const QString imgShallow = writePng(QStringLiteral("core_shallow.png"), qRgb(30, 30, 200));
    const QString imgNoAnchor = writePng(QStringLiteral("core_noanchor.png"), qRgb(30, 200, 30));
    QVERIFY(!imgDeep.isEmpty() && !imgShallow.isEmpty() && !imgNoAnchor.isEmpty());
    const auto addCore = [&](const QString &assetId, const QString &path,
                             const QVariant &depth, bool unresolved) {
      CatalogAsset a;
      a.id = assetId;
      a.type = QStringLiteral("image_reference");
      a.displayName = QFileInfo(path).fileName();
      if (!cat.addAsset(a, &err))
        return false;
      CatalogVersion v;
      v.id = "v-" + assetId;
      v.assetId = assetId;
      v.managed = false;
      v.path = path;
      v.fileName = QFileInfo(path).fileName();
      v.stage = QStringLiteral("RAW");
      if (depth.isValid())
        v.extra.insert(QStringLiteral("depthMd"), depth);
      if (!cat.addVersion(v, &err))
        return false;
      EntityAssetLink l;
      l.entityId = QStringLiteral("well-1");
      l.entityType = QStringLiteral("well");
      l.role = QStringLiteral("core");
      l.assetId = assetId;
      l.isPrimary = false;
      l.unresolved = unresolved;
      return cat.addLink(l, &err);
    };
    QVERIFY2(addCore(QStringLiteral("ast-img1"), imgDeep, 1800.0, false), qPrintable(err));
    QVERIFY2(addCore(QStringLiteral("ast-img2"), imgShallow, 1200.0, false), qPrintable(err));
    QVERIFY2(addCore(QStringLiteral("ast-img3"), imgNoAnchor, {}, false), qPrintable(err)); // 无锚不收
    QVERIFY2(addCore(QStringLiteral("ast-img4"), imgDeep, 1500.0, true), qPrintable(err)); // 未决不收

    // facade 查询面：收录两张（升序），无锚/未决排除。
    ProjectDataFacade facade;
    facade.setCatalog(&cat, dir.path());
    const QVector<WellImageAnchor> anchors =
        facade.imagesFor(QStringLiteral("well-1"));
    QCOMPARE(anchors.size(), 2);
    QCOMPARE(anchors.at(0).depthMd, 1200.0);
    QCOMPARE(anchors.at(1).depthMd, 1800.0);
    QCOMPARE(anchors.at(1).caption, QStringLiteral("core_deep.png"));

    // workflow 全链（同步路径：无任务服务 → loadCurveBodies 直跑）。
    WellSectionWorkflow wf(&cat);
    QSignalSpy spy(&wf, &WellSectionWorkflow::sectionReady);
    wf.request({QStringLiteral("well-1")}, {QStringLiteral("GR")});
    QTRY_COMPARE(spy.size(), 1);
    const QVector<wellsection::Well> wells =
        spy.at(0).at(1).value<QVector<wellsection::Well>>();
    QCOMPARE(wells.size(), 1);
    QCOMPARE(wells.at(0).images.size(), 2);
    QCOMPARE(wells.at(0).images.at(0).md, 1200.0);
    QCOMPARE(wells.at(0).images.at(1).md, 1800.0);
    QVERIFY(!wells.at(0).images.at(0).image.isNull());
    QCOMPARE(wells.at(0).images.at(1).image.size(), QSize(8, 8));
  }

  void syncBuild() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog cat;
    QString err;
    QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
    QVERIFY2(buildCatalog(cat, QDir(dir.path()), &err), qPrintable(err));

    WellSectionWorkflow wf(&cat);
    const auto choices = wf.wellChoices();
    QCOMPARE(choices.size(), 3);
    QCOMPARE(choices[0].id, QString("well-1"));
    QVERIFY(choices[0].hasCoordinates);
    QVERIFY(choices[2].hasCoordinates == false);
    QCOMPARE(wf.availableMnemonics({"well-1", "well-2", "well-3"}),
             QStringList({"DEN", "GR", "NGR", "NPHI", "RT", "SP"}));

    QSignalSpy spy(&wf, &WellSectionWorkflow::sectionReady);
    // 顺序按请求；well-9 不存在 → 告警跳过。
    // SP 只存在于 well-3 的未知单位文件——请求它才触发文件装载/告警。
    // DEN 只存在于 well-1 的 METER 文件——规范别名须按米装载（回归）。
    const int gen = wf.request({"well-2", "well-1", "well-3", "well-9"},
                               {"GR", "RT", "SP", "DEN"});
    QCOMPARE(spy.size(), 1); // 无任务服务 → 同步发射
    QCOMPARE(spy[0][0].toInt(), gen);
    const auto wells =
        spy[0][1].value<QVector<wellsection::Well>>();
    const auto warnings = spy[0][2].toStringList();
    QCOMPARE(wells.size(), 3);
    QCOMPARE(wells[0].id, QString("well-2"));
    QCOMPARE(wells[1].id, QString("well-1"));
    QCOMPARE(wells[2].id, QString("well-3"));
    const QString warnBlob = warnings.join(QLatin1Char('\n'));
    QVERIFY(warnBlob.contains(QStringLiteral("未找到井 well-9")));
    QVERIFY(warnBlob.contains(QStringLiteral("MD")));
    QVERIFY(warnBlob.contains(QStringLiteral("拒收 1 行")));
    QVERIFY(warnBlob.contains(QStringLiteral("tops.dat：第 4 行")));
    QVERIFY(warnBlob.contains(QStringLiteral("深度单位未知")));

    const auto &w1 = wells[1];
    QCOMPARE(w1.tops.size(), 2); // C 顶缺 MD 未参与
    QCOMPARE(w1.tops[0].name, QString("A"));
    QCOMPARE(w1.tops[0].md, 100.0); // 分层已按 MD 升序
    QCOMPARE(w1.tops[1].md, 200.0);
    QCOMPARE(w1.totalDepth, 350.0);
    QVERIFY(w1.hasCoordinates());
    QCOMPARE(w1.x, 100.0);
    QVERIFY(w1.timeDepth.has_value());
    QCOMPARE(w1.timeDepth->status, QStringLiteral("时深表"));
    QCOMPARE(w1.timeDepth->twtAt(1500), 150.0);
    const auto *gr = w1.curve("GR");
    QVERIFY(gr); // 别名：请求 GR → 实际 NGR
    QCOMPARE(gr->mnemonic, QString("GR"));
    QCOMPARE(gr->sourceMnemonic, QString("NGR"));
    QCOMPARE(gr->depths.first(), 500.0f);
    QCOMPARE(gr->values.first(), 10.0f);
    QCOMPARE(gr->depths.size(), 5);
    const auto *rt = w1.curve("RT");
    QVERIFY(rt);
    QCOMPARE(rt->sourceMnemonic, QString("RT"));
    // METER 别名：同 M 按 1.0 缩放装载，不丢文件、不发单位告警。
    const auto *den = w1.curve("DEN");
    QVERIFY2(den, "METER 深度单位的 LAS 曲线须装载（规范别名）");
    QCOMPARE(den->depths.first(), 600.0f);
    QCOMPARE(den->depths.size(), 3);
    QCOMPARE(den->values.first(), 10.0f);
    // 单位告警只用井名（well-1=A1 只有 M/METER 文件；QQ 属 well-3=A3）。
    QVERIFY2(!warnBlob.contains(QStringLiteral("A1 的测井文件深度单位未知")),
             "METER 是规范别名，不得按未知单位丢弃");

    const auto &w2 = wells[0];
    // 就绪口径夹具翻新：三口井都挂了主时深表（wellChoices 过滤所需），
    // well-2 现同样有时深（同一份有效固定列序表）。
    QVERIFY(w2.timeDepth.has_value());
    QVERIFY(std::isnan(w2.totalDepth));
    const auto *gr2 = w2.curve("GR");
    QVERIFY(gr2);
    QCOMPARE(gr2->sourceMnemonic, QString("GR"));
    QVERIFY(qAbs(gr2->depths[0] - 304.8f) < 1e-3f); // FT → 米
    QVERIFY(qAbs(gr2->depths[2] - 305.4096f) < 1e-3f);
    QVERIFY(!w2.curve("RT"));

    const auto &w3 = wells[2];
    QVERIFY(!w3.hasCoordinates());
    QVERIFY(w3.curves.isEmpty()); // 未知深度单位整文件跳过
    QCOMPARE(w3.tops.size(), 1);
  }

  // #480 P3-1：LAS 全量解析失败（头可索引、数据体坏）不再静默丢曲线——
  // warnings 必须指名井与文件，坏文件致剖面曲线缺失有感知。
  void corruptLasBodyWarnsNotSilent() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog cat;
    QString err;
    QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
    QVERIFY2(buildCatalog(cat, QDir(dir.path()), &err), qPrintable(err));
    QVERIFY(addEntity(cat, QStringLiteral("well-4"), QStringLiteral("A4"), true,
                      300, 0, 400));
    // 头完整（parseHeader 可索引 GR）、无 ~A 数据体——全量解析必败
    const QString badLas = dir.filePath(QStringLiteral("a4_truncated.las"));
    QVERIFY(writeText(badLas, QStringLiteral(
                                  "~Version Information\n"
                                  " VERS.                  2.0\n"
                                  " WRAP.                  NO\n"
                                  "~Curve Information\n"
                                  " DEPT.M : depth\n"
                                  " GR.API : gamma\n")));
    QVERIFY(addFileLink(cat, QStringLiteral("well-4"),
                        QStringLiteral("well_log"),
                        QStringLiteral("ast-las4bad"), badLas,
                        QStringLiteral("well_log"), &err));
    WellSectionWorkflow wf(&cat);
    QSignalSpy spy(&wf, &WellSectionWorkflow::sectionReady);
    wf.request({"well-4"}, {"GR"});
    QCOMPARE(spy.size(), 1);
    const auto warnings = spy[0][2].toStringList();
    const QString blob = warnings.join(QLatin1Char('\n'));
    QVERIFY2(blob.contains(QStringLiteral("解析失败")) &&
                  blob.contains(QStringLiteral("A4")),
             qPrintable(blob));
  }

  // 补心海拔链路：catalog 实体 kb → ProjectWell → wellsection::Well
  //（海拔基准面的取数前提）。缺 KB 见 missingKbNotAlignedAtSeaLevel。
  void kbPropagation() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog cat;
    QString err;
    QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
    CatalogEntity e;
    e.id = QStringLiteral("well-1");
    e.entityType = QStringLiteral("well");
    e.name = QStringLiteral("A1");
    e.hasSurface = true;
    e.surfaceX = 100;
    e.surfaceY = 0;
    e.coordinateStatus = QStringLiteral("untransformed");
    e.kb = 25.5;
    QVERIFY2(cat.addEntity(e), "addEntity");
    WellSectionWorkflow wf(&cat);
    QSignalSpy spy(&wf, &WellSectionWorkflow::sectionReady);
    wf.request({QStringLiteral("well-1")}, {});
    QCOMPARE(spy.size(), 1);
    const auto wells = spy[0][1].value<QVector<wellsection::Well>>();
    QCOMPARE(wells.size(), 1);
    QCOMPARE(wells[0].kb, 25.5);
    // 井深表/偏移走 datum（Elevation → 25.5）。
    QCOMPARE(wellsection::datumOffset(
                 wells[0],
                 wellsection::Datum{wellsection::DatumMode::Elevation, QString()}),
             25.5);
  }

  // catalog 井 A 的 KB 为 NaN、井 B 为 100、井 C 为 0，同一 MD 顶。
  // request 填井后再进剖面：海拔模式下 A 不按 0 对齐（y 非有限，不是 y=MD）；
  // 真实 KB 为 0 的 C 仍画在 y = MD。
  void missingKbNotAlignedAtSeaLevel() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog cat;
    QString err;
    QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
    auto addWell = [&](const QString &id, const QString &name, double kb,
                       double x) {
      CatalogEntity e;
      e.id = id;
      e.entityType = QStringLiteral("well");
      e.name = name;
      e.hasSurface = true;
      e.surfaceX = x;
      e.surfaceY = 0;
      e.coordinateStatus = QStringLiteral("untransformed");
      e.kb = kb;
      return cat.addEntity(e);
    };
    QVERIFY(addWell(QStringLiteral("well-a"), QStringLiteral("A"), qQNaN(), 0));
    QVERIFY(addWell(QStringLiteral("well-b"), QStringLiteral("B"), 100.0, 100));
    QVERIFY(addWell(QStringLiteral("well-c"), QStringLiteral("C"), 0.0, 200));
    QVERIFY(std::isnan(cat.entityById(QStringLiteral("well-a")).kb));
    QCOMPARE(cat.entityById(QStringLiteral("well-c")).kb, 0.0);

    const QString topsPath = dir.filePath(QStringLiteral("tops.dat"));
    QVERIFY(writeText(
        topsPath,
        QStringLiteral(
            "#WellTops File From SMI\n"
            "#WellName    Name         MD           X            Y            Z            TVD          Time(ms)\n"
            "A            D61          1000.000     0.000        0.000        -1000.000    1000.000     -99999.000\n"
            "B            D61          1000.000     100.000      0.000        -900.000     1000.000     -99999.000\n"
            "C            D61          1000.000     200.000      0.000        -1000.000    1000.000     -99999.000\n")));
    QVERIFY(addFileLink(cat, QStringLiteral("well-a"), QStringLiteral("tops"),
                        QStringLiteral("ast-tops-a"), topsPath,
                        QStringLiteral("well_stratification"), &err));
    QVERIFY(addFileLink(cat, QStringLiteral("well-b"), QStringLiteral("tops"),
                        QStringLiteral("ast-tops-b"), topsPath,
                        QStringLiteral("well_stratification"), &err));
    QVERIFY(addFileLink(cat, QStringLiteral("well-c"), QStringLiteral("tops"),
                        QStringLiteral("ast-tops-c"), topsPath,
                        QStringLiteral("well_stratification"), &err));

    WellSectionWorkflow wf(&cat);
    QSignalSpy spy(&wf, &WellSectionWorkflow::sectionReady);
    wf.request({QStringLiteral("well-a"), QStringLiteral("well-b"),
                QStringLiteral("well-c")},
               {});
    QCOMPARE(spy.size(), 1);
    const auto wells = spy[0][1].value<QVector<wellsection::Well>>();
    QCOMPARE(wells.size(), 3);
    const wellsection::Well *a = nullptr;
    const wellsection::Well *b = nullptr;
    const wellsection::Well *c = nullptr;
    for (const wellsection::Well &w : wells) {
      if (w.id == QLatin1String("well-a"))
        a = &w;
      else if (w.id == QLatin1String("well-b"))
        b = &w;
      else if (w.id == QLatin1String("well-c"))
        c = &w;
    }
    QVERIFY(a && b && c);
    QVERIFY(std::isnan(a->kb));
    QCOMPARE(b->kb, 100.0);
    QCOMPARE(c->kb, 0.0);
    const double md = a->topMd(QStringLiteral("D61"));
    QCOMPARE(md, 1000.0);
    QCOMPARE(b->topMd(QStringLiteral("D61")), md);
    QCOMPARE(c->topMd(QStringLiteral("D61")), md);

    // 剖面：显示深 = MD − datumOffset，y = (显示深 − 窗顶) × px（px=1，
    // 与 SceneState::yForMd 同式）。画在 y = MD 即偏移 0。
    const wellsection::Datum elev{wellsection::DatumMode::Elevation, QString()};
    const double offA = wellsection::datumOffset(*a, elev);
    const double offB = wellsection::datumOffset(*b, elev);
    const double offC = wellsection::datumOffset(*c, elev);
    QVERIFY(!std::isfinite(offA));
    QCOMPARE(offB, 100.0);
    QCOMPARE(offC, 0.0);
    const auto window = wellsection::depthWindow(wells, elev);
    // B 显示 900、C 显示 1000，跨度 100 → pad 5。A 不进窗。
    QCOMPARE(window.top, 895.0);
    QCOMPARE(window.base, 1005.0);
    const double yMd = md - window.top;
    const double yA = (md - offA) - window.top;
    const double yB = (md - offB) - window.top;
    const double yC = (md - offC) - window.top;
    QCOMPARE(yMd, 105.0);
    QVERIFY(!std::isfinite(yA)); // 不画，而不是画在 y = MD
    QCOMPARE(yB, 5.0);
    QCOMPARE(yC, yMd); // 海平面井仍按 0 对齐
  }

  // 井序/连线改接 round-trip 写回 project.sqlite 且版本号正确推进（Oracle #2）。
  void sectionStoreRoundTrip() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath = QDir(dir.path()).filePath(QStringLiteral(
        "test.project.sqlite"));
    metadata::WellSectionStore store(dbPath);
    QString err;
    QVERIFY2(store.open(&err), qPrintable(err));

    // 新库无行 → version 0。
    auto rec = store.load(QStringLiteral("default"), &err);
    QVERIFY(err.isEmpty());
    QCOMPARE(rec.version, 0);
    QVERIFY(!rec.valid());

    // 首存：井序 + 断开的连线；version 1。
    QVector<metadata::WellSectionLinkOverride> links;
    links << metadata::WellSectionLinkOverride{
        QStringLiteral("well-1"), QStringLiteral("well-2"),
        QStringLiteral("A"), false};
    rec = store.save(QStringLiteral("default"),
                     {QStringLiteral("well-2"), QStringLiteral("well-1"),
                      QStringLiteral("well-3")},
                     links, wellsection::DepthDomain::MD, std::nullopt, &err);
    QVERIFY2(rec.valid(), qPrintable(err));
    QCOMPARE(rec.version, 1);

    // 重开新实例读回：井序逐位一致，改接集一致。
    metadata::WellSectionStore reopened(dbPath);
    rec = reopened.load(QStringLiteral("default"), &err);
    QVERIFY(rec.valid());
    QCOMPARE(rec.version, 1);
    QCOMPARE(rec.wellIds,
             QStringList({QStringLiteral("well-2"), QStringLiteral("well-1"),
                          QStringLiteral("well-3")}));
    QCOMPARE(rec.linkOverrides.size(), 1);
    QCOMPARE(rec.linkOverrides[0].leftWellId, QStringLiteral("well-1"));
    QCOMPARE(rec.linkOverrides[0].rightWellId, QStringLiteral("well-2"));
    QCOMPARE(rec.linkOverrides[0].topName, QStringLiteral("A"));
    QVERIFY(!rec.linkOverrides[0].connected);

    // 再存（重排井序 + 重连）→ version 2；旧值被替换非追加。
    links[0].connected = true;
    rec = reopened.save(QStringLiteral("default"),
                        {QStringLiteral("well-3"), QStringLiteral("well-1")},
                        links, wellsection::DepthDomain::MD, std::nullopt, &err);
    QCOMPARE(rec.version, 2);
    auto rec2 = reopened.load(QStringLiteral("default"), &err);
    QCOMPARE(rec2.version, 2);
    QCOMPARE(rec2.wellIds.size(), 2);
    QVERIFY(rec2.linkOverrides[0].connected);

    // 多节互不干扰：另一节 id 各自版本从 1 起。
    rec = reopened.save(QStringLiteral("fence-1"),
                        {QStringLiteral("well-1")}, {},
                        wellsection::DepthDomain::MD, std::nullopt, &err);
    QCOMPARE(rec.version, 1);
    QCOMPARE(reopened.load(QStringLiteral("default"), &err).version, 2);

    // 分隔符转义：井 id/顶名含 , ; | \ 时 round-trip 不坏行。
    metadata::WellSectionStore escStore(dbPath);
    QVector<metadata::WellSectionLinkOverride> weird;
    weird << metadata::WellSectionLinkOverride{
        QStringLiteral("well,a"), QStringLiteral("well;b"),
        QStringLiteral("顶|名\\反斜杠"), false};
    const auto escRec = escStore.save(
        QStringLiteral("default"),
        {QStringLiteral("well,a"), QStringLiteral("well;b"),
         QStringLiteral("w|3"), QStringLiteral("w;4")},
        weird, wellsection::DepthDomain::MD, std::nullopt, &err);
    QVERIFY(escRec.valid());
    QCOMPARE(escRec.version, 3); // default 节第三次落盘
    const auto escBack =
        escStore.load(QStringLiteral("default"), &err);
    QCOMPARE(escBack.wellIds,
             QStringList({QStringLiteral("well,a"),
                          QStringLiteral("well;b"), QStringLiteral("w|3"),
                          QStringLiteral("w;4")}));
    QCOMPARE(escBack.linkOverrides.size(), 1);
    QCOMPARE(escBack.linkOverrides[0].leftWellId, QStringLiteral("well,a"));
    QCOMPARE(escBack.linkOverrides[0].topName,
             QStringLiteral("顶|名\\反斜杠"));
    QVERIFY(!escBack.linkOverrides[0].connected);

  }

  // 深度域入剖面状态（方向 69）：round-trip + 旧库无列迁移（缺字段默认 MD）。
  // #476：井 id 列的空段不得丢弃——load() 此前丢空段，空 id 静默少读
  // 一口井。keepEmpty 后逐位往返。
  void sectionStoreEmptyWellIdRoundTrips() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath = QDir(dir.path()).filePath(QStringLiteral(
        "empty.project.sqlite"));
    metadata::WellSectionStore store(dbPath);
    QString err;
    QVERIFY2(store.open(&err), qPrintable(err));
    const QStringList ids = {QStringLiteral("well-1"), QString(),
                             QStringLiteral("well-3")};
    const auto rec = store.save(QStringLiteral("default"), ids, {},
                                wellsection::DepthDomain::MD, std::nullopt, &err);
    QVERIFY2(rec.valid(), qPrintable(err));
    metadata::WellSectionStore reopened(dbPath);
    const auto back = reopened.load(QStringLiteral("default"), &err);
    QVERIFY2(back.valid(), qPrintable(err));
    QCOMPARE(back.wellIds.size(), 3); // 空 id 也是一口井位——不少读
    QCOMPARE(back.wellIds, ids);
  }

  // L2.4：零口井剖面往返后不得变成一口空 id 的井。splitEscaped 的 keepEmpty
  // 只保段间/尾随空段；整格为空（well_ids 落空串）必须读回零段。
  void sectionStoreZeroWellsRoundTripsAsEmpty() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath = QDir(dir.path()).filePath(QStringLiteral(
        "zero.project.sqlite"));
    metadata::WellSectionStore store(dbPath);
    QString err;
    QVERIFY2(store.open(&err), qPrintable(err));
    const auto rec = store.save(QStringLiteral("default"), QStringList(), {},
                                wellsection::DepthDomain::MD, std::nullopt, &err);
    QVERIFY2(rec.valid(), qPrintable(err));
    QCOMPARE(rec.wellIds.size(), 0);
    metadata::WellSectionStore reopened(dbPath);
    const auto back = reopened.load(QStringLiteral("default"), &err);
    QVERIFY2(back.valid(), qPrintable(err));
    QCOMPARE(back.wellIds.size(), 0); // 不是 1 口空 id 的井
    QCOMPARE(rec.version, back.version);
  }

  void sectionStoreDepthDomain() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath = QDir(dir.path()).filePath(QStringLiteral(
        "t.project.sqlite"));

    // 旧 schema 夹具：方向 69 前的五列表（无 depth_domain），直接写一行——
    // 模拟用户工程库的旧数据。连接名避开 store 的命名空间。
    {
      QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                                  QStringLiteral("oldschema_setup"));
      db.setDatabaseName(dbPath);
      QVERIFY(db.open());
      QSqlQuery schema(db);
      QVERIFY(schema.exec(QStringLiteral(
          "CREATE TABLE well_section_edits ("
          "section_id TEXT PRIMARY KEY, well_ids TEXT NOT NULL, "
          "link_overrides TEXT NOT NULL, version INTEGER NOT NULL, "
          "updated_utc TEXT NOT NULL)")));
      QVERIFY(schema.exec(QStringLiteral(
          "INSERT INTO well_section_edits VALUES "
          "('default', 'well-1', '', 1, '2026-01-01T00:00:00.000')")));
      db.close();
      QSqlDatabase::removeDatabase(QStringLiteral("oldschema_setup"));
    }

    // 旧库打开 → 补列迁移；旧行读回 depthDomain = MD（向后兼容口径）。
    metadata::WellSectionStore store(dbPath);
    QString err;
    QVERIFY2(store.open(&err), qPrintable(err));
    auto rec = store.load(QStringLiteral("default"), &err);
    QVERIFY(rec.valid());
    QCOMPARE(rec.version, 1);
    QCOMPARE(rec.wellIds, QStringList({QStringLiteral("well-1")}));
    QCOMPARE(rec.depthDomain, wellsection::DepthDomain::MD);

    // 存 TVD → 重开新实例读回 TVD（工程级 round-trip）。
    rec = store.save(QStringLiteral("default"),
                     {QStringLiteral("well-1"), QStringLiteral("well-2")}, {},
                     wellsection::DepthDomain::TVD, std::nullopt, &err);
    QVERIFY2(rec.valid(), qPrintable(err));
    QCOMPARE(rec.depthDomain, wellsection::DepthDomain::TVD);
    metadata::WellSectionStore reopened(dbPath);
    rec = reopened.load(QStringLiteral("default"), &err);
    QCOMPARE(rec.depthDomain, wellsection::DepthDomain::TVD);
    // 缺省参数 = MD（不显式给域时落 MD）。
    rec = reopened.save(QStringLiteral("fence-1"),
                        {QStringLiteral("well-1")}, {},
                        wellsection::DepthDomain::MD, std::nullopt, &err);
    QVERIFY(rec.valid());
    QCOMPARE(reopened.load(QStringLiteral("fence-1"), &err).depthDomain,
             wellsection::DepthDomain::MD);

    // 无记录 ≠ MD 覆盖（R1-3 M1）：壳层恢复分支据 rec.valid() 判别——
    // 无行时 load 返回 version 0（invalid），面板保留 QSettings 缺省偏好，
    // 不得被 store 缺省 MD 静默盖回；显式落过库的记录（哪怕 MD）valid() 为
    // 真，恢复路径才以工程级覆盖。壳层 lambda 不可测，此处钉 store 层判别
    // 语义。
    const QString freshPath = QDir(dir.path()).filePath(QStringLiteral(
        "fresh.project.sqlite"));
    metadata::WellSectionStore fresh(freshPath);
    QVERIFY2(fresh.open(&err), qPrintable(err));
    rec = fresh.load(QStringLiteral("default"), &err);
    QVERIFY(!rec.valid());
    QCOMPARE(rec.version, 0);
    QCOMPARE(rec.depthDomain, wellsection::DepthDomain::MD); // 结构缺省
    rec = fresh.save(QStringLiteral("default"), {QStringLiteral("well-1")},
                     {}, wellsection::DepthDomain::MD, std::nullopt, &err);
    QVERIFY2(rec.valid(), qPrintable(err)); // 显式 MD = 有效工程级状态
    QCOMPARE(fresh.load(QStringLiteral("default"), &err).depthDomain,
             wellsection::DepthDomain::MD);
  }

  // 断层投绘：FaultSetStore 断面 mesh ∩ 井径 curtain → FaultTrace 集。
  void faultProjectionFromStore() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    FaultSetStore fstore(
        QDir(dir.path()).filePath(QStringLiteral("f.project.sqlite")));
    QString err;
    QVERIFY2(fstore.open(&err), qPrintable(err));

    paleo::fault::FaultSet set;
    const QString fid = set.addFault(QStringLiteral("F1"));
    paleo::fault::FaultSurfaceMesh mesh;
    // 倾斜平面：x∈[0,100]、y∈[-50,50]、z=x/10（x=20→2，x=80→8）。
    mesh.vertices = {{0, -50, 0, QString(), -1},
                     {100, -50, 10, QString(), -1},
                     {100, 50, 10, QString(), -1},
                     {0, 50, 0, QString(), -1}};
    mesh.triangles = {{0, 1, 2}, {0, 2, 3}};
    QVERIFY(set.setSurface(fid, mesh));
    QVERIFY(fstore.save(set, &err));

    DataCatalog cat;
    WellSectionWorkflow wf(&cat);
    // 无 store → 状态提示。
    const auto none = wf.faultProjection({});
    QVERIFY(!none.status.isEmpty());
    QVERIFY(none.traces.isEmpty());

    wf.setFaultSetStore(&fstore);
    auto mk = [](const QString &id, double x) {
      wellsection::Well w;
      w.id = id;
      w.x = x;
      w.y = 0;
      return w;
    };
    const auto fp = wf.faultProjection({mk("w1", 20), mk("w2", 80)});
    QCOMPARE(fp.status, QString());
    QCOMPARE(fp.traces.size(), 1);
    QCOMPARE(fp.traces[0].faultName, QStringLiteral("F1"));
    QVERIFY(fp.traces[0].points.size() >= 2);
    QCOMPARE(fp.traces[0].points.first().along, 0.0);
    QCOMPARE(fp.traces[0].points.last().along, 1.0);
    QCOMPARE(qRound(fp.traces[0].points.first().depth * 10), 20); // x=20→2
    QCOMPARE(qRound(fp.traces[0].points.last().depth * 10), 80);  // x=80→8
    // 井位远离断面 → 状态「不穿过」。
    const auto miss = wf.faultProjection({mk("a", 200), mk("b", 300)});
    QVERIFY(miss.traces.isEmpty());
    QVERIFY(!miss.status.isEmpty());
    // 缺坐标 → 状态提示。
    wellsection::Well nox;
    nox.id = QStringLiteral("n");
    const auto bad = wf.faultProjection({mk("w1", 20), nox});
    QVERIFY(bad.traces.isEmpty());
    QVERIFY(!bad.status.isEmpty());
  }

  // 相代码充填段：catalog 派生资产 well_facies_intervals 最新版本 → 各井
  // facies（升序、按 wellId 匹配；无资产 → 空）。
  void faciesSegmentsAttached() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog cat;
    QString err;
    QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
    QVERIFY2(buildCatalog(cat, QDir(dir.path()), &err), qPrintable(err));

    const QString jsonPath = dir.filePath(QStringLiteral("well-facies.json"));
    QVERIFY(writeText(jsonPath, QStringLiteral(
                                   "{\"schema\":1,\"intervals\":["
                                   "{\"wellId\":\"well-2\",\"top\":120,\"base\":180,\"classId\":3,\"meanConfidence\":0.8,\"sampleCount\":12},"
                                   "{\"wellId\":\"well-1\",\"top\":100,\"base\":150,\"classId\":0,\"meanConfidence\":0.7,\"sampleCount\":9},"
                                   "{\"wellId\":\"well-1\",\"top\":150,\"base\":200,\"classId\":11,\"meanConfidence\":0.6,\"sampleCount\":8},"
                                   "{\"wellId\":\"well-9\",\"top\":1,\"base\":2,\"classId\":1,\"meanConfidence\":0.5,\"sampleCount\":1}"
                                   "]}")));
    // 资产 + 两版（v1 旧数据，v2 新数据）——只取最新。
    const QString v1 = dir.filePath(QStringLiteral("well-facies-v1.json"));
    QVERIFY(writeText(v1, QStringLiteral(
                                "{\"schema\":1,\"intervals\":["
                                "{\"wellId\":\"well-1\",\"top\":1,\"base\":2,\"classId\":9,\"meanConfidence\":0.1,\"sampleCount\":1}"
                                "]}")));
    CatalogAsset a;
    a.id = QStringLiteral("fa-1");
    a.type = QStringLiteral("well_facies_intervals");
    a.format = QStringLiteral("json");
    a.displayName = QStringLiteral("well-facies.json");
    QVERIFY2(cat.addAsset(a, &err), qPrintable(err));
    for (const auto &vp : {std::pair<QString, QString>{QStringLiteral("fv-1"), v1},
                           std::pair<QString, QString>{QStringLiteral("fv-2"), jsonPath}}) {
      CatalogVersion v;
      v.id = vp.first;
      v.assetId = a.id;
      v.managed = false;
      v.path = vp.second;
      v.stage = QStringLiteral("DERIVED");
      v.versionNumber = vp.first == QLatin1String("fv-2") ? 2 : 1;
      QVERIFY2(cat.addVersion(v, &err), qPrintable(err));
    }

    WellSectionWorkflow wf(&cat);
    QSignalSpy spy(&wf, &WellSectionWorkflow::sectionReady);
    wf.request({QStringLiteral("well-1"), QStringLiteral("well-2")}, {});
    QCOMPARE(spy.size(), 1);
    const auto wells = spy[0][1].value<QVector<wellsection::Well>>();
    QCOMPARE(wells.size(), 2);
    // well-1：两段（v2 数据、非 v1），升序。
    QCOMPARE(wells[0].facies.size(), 2);
    QCOMPARE(wells[0].facies[0].topMd, 100.0);
    QCOMPARE(wells[0].facies[0].classId, 0);
    QCOMPARE(wells[0].facies[1].classId, 11);
    // well-2：一段。
    QCOMPARE(wells[1].facies.size(), 1);
    QCOMPARE(wells[1].facies[0].classId, 3);
    QVERIFY(wells[1].facies[0].baseMd > wells[1].facies[0].topMd);

    // 跨请求解析缓存：第二次请求走缓存命中路径，相段结果一致
    //（此前每请求整文件重读 JSON）。
    spy.clear();
    wf.request({QStringLiteral("well-1"), QStringLiteral("well-2")}, {});
    QCOMPARE(spy.size(), 1);
    const auto wells2 = spy[0][1].value<QVector<wellsection::Well>>();
    QCOMPARE(wells2[0].facies.size(), 2);
    QCOMPARE(wells2[0].facies[0].topMd, 100.0);
    QCOMPARE(wells2[0].facies[1].classId, 11);
    QCOMPARE(wells2[1].facies.size(), 1);
    QCOMPARE(wells2[1].facies[0].classId, 3);
  }

  // TVD 域数据源：trajectory 角色井斜 → 各井 survey；无链接 = 无测斜（不
  // 告警：非数据损坏，TVD 域如实标注不可用）；坏表 → surveyError 如实 +
  // 告警（不下拽邻居）。
  void trajectoryAttached() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog cat;
    QString err;
    QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
    QVERIFY2(buildCatalog(cat, QDir(dir.path()), &err), qPrintable(err));
    // well-1：有效文本站表（造斜-稳斜）。
    const QString devPath = dir.filePath(QStringLiteral("dev.dat"));
    QVERIFY(writeText(devPath, QStringLiteral(
                                   "# MD INCL AZI\n"
                                   "0.0 0.0 0.0\n"
                                   "1000.0 30.0 0.0\n"
                                   "2000.0 30.0 0.0\n")));
    QVERIFY2(addFileLink(cat, QStringLiteral("well-1"),
                         QStringLiteral("trajectory"),
                         QStringLiteral("dev-1"), devPath,
                         QStringLiteral("well_deviation"), &err),
             qPrintable(err));
    // well-3：坏站表（MD 重复）——不可解析。
    const QString badPath = dir.filePath(QStringLiteral("dev-bad.dat"));
    QVERIFY(writeText(badPath, QStringLiteral("0.0 10.0 0.0\n0.0 20.0 90.0\n")));
    QVERIFY2(addFileLink(cat, QStringLiteral("well-3"),
                         QStringLiteral("trajectory"),
                         QStringLiteral("dev-3"), badPath,
                         QStringLiteral("well_deviation"), &err),
             qPrintable(err));

    WellSectionWorkflow wf(&cat);
    QSignalSpy spy(&wf, &WellSectionWorkflow::sectionReady);
    wf.request({QStringLiteral("well-1"), QStringLiteral("well-2"),
                QStringLiteral("well-3")},
               {});
    QCOMPARE(spy.size(), 1);
    const auto wells = spy[0][1].value<QVector<wellsection::Well>>();
    QCOMPARE(wells.size(), 3);
    // well-1：survey 挂载，TVD < MD（造斜）。
    QVERIFY(wells[0].survey.has_value());
    QVERIFY(wells[0].surveyError.isEmpty());
    QVERIFY(wells[0].tvdOf(1500.0) < 1500.0);
    QVERIFY(wells[0].tvdDisplayable());
    // well-2：无链接 = 无测斜——TVD≡MD、无告警（非数据损坏；TVD 域如实
    // 标注不可用）。
    QVERIFY(!wells[1].survey.has_value());
    QVERIFY(wells[1].surveyError.isEmpty());
    QCOMPARE(wells[1].tvdOf(1500.0), 1500.0);
    // well-3：坏表 → surveyError 如实 + 告警含井名。
    QVERIFY(!wells[2].survey.has_value());
    QVERIFY(!wells[2].surveyError.isEmpty());
    QVERIFY(!wells[2].tvdDisplayable());
    const QStringList warnings = spy[0][2].toStringList();
    bool warned = false;
    for (const QString &w : warnings)
      warned = warned || (w.contains(QStringLiteral("A3")) &&
                          w.contains(wells[2].surveyError));
    QVERIFY2(warned, "坏表井应在告警中如实点名");
    // well-2（无测斜）不应出现在任何井斜告警里——不告警是对的（非数据
    // 损坏，TVD 域如实标注即可）。注意只圈井斜告警：
    // 分层读面诊断（f7fe2311 起）按井名挂，共享 tops 文件的文件级
    // 拒收行会如实落在 A2 名下，与本断言无关。
    for (const QString &w : warnings)
      QVERIFY2(!w.contains(QStringLiteral("井斜轨迹")) ||
                   !w.contains(QStringLiteral("A2")),
               "无测斜井（A2）不应出现在任何井斜告警里");

    // 同一坏文件挂多口井：每口都必须如实标注（error 出参按调用写明，
    // 不靠 lastError 残留对比——轮 1 修复的回归面）。
    DataCatalog cat2;
    QTemporaryDir dir2;
    QVERIFY(dir2.isValid());
    QVERIFY2(cat2.open(dir2.path(), &err), qPrintable(err));
    QVERIFY2(buildCatalog(cat2, QDir(dir2.path()), &err), qPrintable(err));
    const QString badShared =
        QDir(dir2.path()).filePath(QStringLiteral("dev-shared.dat"));
    QVERIFY(writeText(badShared, QStringLiteral("0.0 10.0 0.0\n0.0 20.0 90.0\n")));
    QVERIFY2(addFileLink(cat2, QStringLiteral("well-1"),
                         QStringLiteral("trajectory"),
                         QStringLiteral("dev-s1"), badShared,
                         QStringLiteral("well_deviation"), &err),
             qPrintable(err));
    QVERIFY2(addFileLink(cat2, QStringLiteral("well-2"),
                         QStringLiteral("trajectory"),
                         QStringLiteral("dev-s2"), badShared,
                         QStringLiteral("well_deviation"), &err),
             qPrintable(err));
    WellSectionWorkflow wf2(&cat2);
    QSignalSpy spy2(&wf2, &WellSectionWorkflow::sectionReady);
    wf2.request({QStringLiteral("well-1"), QStringLiteral("well-2")}, {});
    const auto wells2 = spy2[0][1].value<QVector<wellsection::Well>>();
    QCOMPARE(wells2.size(), 2);
    for (const auto &w : wells2)
      QVERIFY2(!w.surveyError.isEmpty() && !w.tvdDisplayable(),
               "共享坏文件的两口井都必须标 TVD 不可用");
    const QStringList warnings2 = spy2[0][2].toStringList();
    int hits = 0;
    for (const QString &w : warnings2)
      if (w.contains(QStringLiteral("井斜轨迹不可用")))
        ++hits;
    QCOMPARE(hits, 2);
  }

  // 第二解释源（方向 69 扩展）：role=="cuttings" 岩屑录井文件（CSV 夹具）。
  // 优先级（按井）：有该井段的 well_litho_intervals > cuttings > 无（GR
  // 回落）；cuttings 段 source=Interpreted、provenance=「岩屑录井」；
  // 读失败告警带 fileName。
  void cuttingsLithoSecondSource() {
    const auto seedCuttings = [](DataCatalog &cat, const QString &wellId,
                                 const QString &assetId, const QString &path,
                                 QString *err, int versionNumber = 1) {
      CatalogAsset a;
      a.id = assetId;
      a.type = QStringLiteral("cuttings");
      a.displayName = QFileInfo(path).fileName();
      if (!cat.addAsset(a, err))
        return false;
      CatalogVersion v;
      v.id = QStringLiteral("v-") + assetId;
      v.assetId = assetId;
      v.versionNumber = versionNumber;
      v.managed = false;
      v.path = path;
      v.fileName = QFileInfo(path).fileName();
      v.stage = QStringLiteral("RAW");
      if (!cat.addVersion(v, err))
        return false;
      EntityAssetLink l;
      l.entityId = wellId;
      l.entityType = QStringLiteral("well");
      l.role = QStringLiteral("cuttings");
      l.assetId = assetId;
      l.isPrimary = true;
      return cat.addLink(l, err);
    };
    const auto csvText = QStringLiteral(
        "顶深,底深,岩性,描述\n"
        "150,200,泥岩,深灰色\n"
        "100,150,细砂岩,褐灰色\n");

    // 仅 cuttings → cuttings 生效（升序、词面/深度对、来源标注）。
    {
      QTemporaryDir dir;
      QVERIFY(dir.isValid());
      DataCatalog cat;
      QString err;
      QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
      QVERIFY2(buildCatalog(cat, QDir(dir.path()), &err), qPrintable(err));
      const QString csvPath = dir.filePath(QStringLiteral("cuttings.csv"));
      QVERIFY(writeText(csvPath, csvText));
      QVERIFY2(seedCuttings(cat, QStringLiteral("well-1"),
                            QStringLiteral("cut-1"), csvPath, &err),
               qPrintable(err));

      WellSectionWorkflow wf(&cat);
      QSignalSpy spy(&wf, &WellSectionWorkflow::sectionReady);
      wf.request({QStringLiteral("well-1"), QStringLiteral("well-2")}, {});
      QCOMPARE(spy.size(), 1);
      const auto wells = spy[0][1].value<QVector<wellsection::Well>>();
      QCOMPARE(wells.size(), 2);
      QCOMPARE(wells[0].litho.size(), 2);
      QCOMPARE(wells[0].litho[0].topMd, 100.0);
      QCOMPARE(wells[0].litho[0].baseMd, 150.0);
      QCOMPARE(wells[0].litho[0].litho, QStringLiteral("细砂岩"));
      QCOMPARE(wells[0].litho[1].topMd, 150.0);
      QCOMPARE(wells[0].litho[1].litho, QStringLiteral("泥岩"));
      for (const auto &seg : wells[0].litho) {
        QCOMPARE(seg.source, wellsection::LithoSource::Interpreted);
        QCOMPARE(seg.provenance, QStringLiteral("岩屑录井（cuttings.csv）"));
      }
      // well-2 无 cuttings 链接 → 空（GR 回落是正常态，不告警）。
      QVERIFY(wells[1].litho.isEmpty());
      for (const QString &w : spy[0][2].toStringList())
        QVERIFY2(!w.contains(QStringLiteral("岩屑")),
                 "正常路径不应有岩屑告警");
    }

    // 优先级：同井并存解释资产与 cuttings → 解释资产（well_litho_intervals）胜出。
    {
      QTemporaryDir dir;
      QVERIFY(dir.isValid());
      DataCatalog cat;
      QString err;
      QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
      QVERIFY2(buildCatalog(cat, QDir(dir.path()), &err), qPrintable(err));
      const QString csvPath = dir.filePath(QStringLiteral("cuttings.csv"));
      QVERIFY(writeText(csvPath, csvText));
      QVERIFY2(seedCuttings(cat, QStringLiteral("well-1"),
                            QStringLiteral("cut-1"), csvPath, &err),
               qPrintable(err));
      const QString jsonPath = dir.filePath(QStringLiteral("well-litho.json"));
      QVERIFY(writeText(jsonPath, QStringLiteral(
                                      "{\"schema\":1,\"intervals\":["
                                      "{\"wellId\":\"well-1\",\"top\":10,"
                                      "\"base\":20,\"litho\":\"解释泥岩\"}]}")));
      QVERIFY2(addFileLink(cat, QStringLiteral("well-1"),
                           QStringLiteral("interpretation"),
                           QStringLiteral("li-1"), jsonPath,
                           QStringLiteral("well_litho_intervals"), &err),
               qPrintable(err));

      WellSectionWorkflow wf(&cat);
      QSignalSpy spy(&wf, &WellSectionWorkflow::sectionReady);
      wf.request({QStringLiteral("well-1")}, {});
      const auto wells = spy[0][1].value<QVector<wellsection::Well>>();
      QCOMPARE(wells[0].litho.size(), 1);
      QCOMPARE(wells[0].litho[0].litho, QStringLiteral("解释泥岩"));
      QCOMPARE(wells[0].litho[0].provenance, QString()); // 老资产无 provenance
    }

    // 诚实面：注册后删掉文件 → 读取失败告警（带 fileName）+ 段为空。
    {
      QTemporaryDir dir;
      QVERIFY(dir.isValid());
      DataCatalog cat;
      QString err;
      QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
      QVERIFY2(buildCatalog(cat, QDir(dir.path()), &err), qPrintable(err));
      const QString csvPath = dir.filePath(QStringLiteral("cuttings.csv"));
      QVERIFY(writeText(csvPath, csvText));
      QVERIFY2(seedCuttings(cat, QStringLiteral("well-1"),
                            QStringLiteral("cut-1"), csvPath, &err),
               qPrintable(err));
      QVERIFY(QFile::remove(csvPath));

      WellSectionWorkflow wf(&cat);
      QSignalSpy spy(&wf, &WellSectionWorkflow::sectionReady);
      wf.request({QStringLiteral("well-1")}, {});
      const auto wells = spy[0][1].value<QVector<wellsection::Well>>();
      QVERIFY(wells[0].litho.isEmpty());
      bool readWarned = false;
      for (const QString &w : spy[0][2].toStringList())
        readWarned = readWarned || (w.contains(QStringLiteral("岩屑录井文件读取失败")) &&
                                    w.contains(QStringLiteral("cuttings.csv")));
      QVERIFY2(readWarned, "读失败要如实告警并点名文件（回落不是静默伪装）");
    }

    // 按井兜底（M1 修复面）：井有解释资产链接、但资产内无该井段（只有其它
    // 井的段）→ cuttings 兜底生效；资产可读且对他人有段 → 不新增告警。
    {
      QTemporaryDir dir;
      QVERIFY(dir.isValid());
      DataCatalog cat;
      QString err;
      QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
      QVERIFY2(buildCatalog(cat, QDir(dir.path()), &err), qPrintable(err));
      const QString csvPath = dir.filePath(QStringLiteral("cuttings.csv"));
      QVERIFY(writeText(csvPath, csvText));
      QVERIFY2(seedCuttings(cat, QStringLiteral("well-1"),
                            QStringLiteral("cut-1"), csvPath, &err),
               qPrintable(err));
      const QString jsonPath = dir.filePath(QStringLiteral("well-litho.json"));
      QVERIFY(writeText(jsonPath, QStringLiteral(
                                      "{\"schema\":1,\"intervals\":["
                                      "{\"wellId\":\"well-9\",\"top\":10,"
                                      "\"base\":20,\"litho\":\"解释泥岩\"}]}")));
      QVERIFY2(addFileLink(cat, QStringLiteral("well-1"),
                           QStringLiteral("interpretation"),
                           QStringLiteral("li-1"), jsonPath,
                           QStringLiteral("well_litho_intervals"), &err),
               qPrintable(err));

      WellSectionWorkflow wf(&cat);
      QSignalSpy spy(&wf, &WellSectionWorkflow::sectionReady);
      wf.request({QStringLiteral("well-1")}, {});
      QCOMPARE(spy.size(), 1);
      const auto wells = spy[0][1].value<QVector<wellsection::Well>>();
      QCOMPARE(wells.size(), 1);
      QCOMPARE(wells[0].litho.size(), 2);
      QCOMPARE(wells[0].litho[0].litho, QStringLiteral("细砂岩"));
      for (const auto &seg : wells[0].litho) {
        QCOMPARE(seg.source, wellsection::LithoSource::Interpreted);
        QCOMPARE(seg.provenance, QStringLiteral("岩屑录井（cuttings.csv）"));
      }
      for (const QString &w : spy[0][2].toStringList())
        QVERIFY2(!w.contains(QStringLiteral("解释岩性资产")) &&
                     !w.contains(QStringLiteral("岩屑")),
                 "无该井段的按井兜底不应新增告警");
    }

    // 多份 cuttings 链接：取最新版本，落选版本进警告 + 写入 asset extra
    {
      QTemporaryDir dir;
      QVERIFY(dir.isValid());
      DataCatalog cat;
      QString err;
      QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
      QVERIFY2(buildCatalog(cat, QDir(dir.path()), &err), qPrintable(err));

      const QString csvOldPath = dir.filePath(QStringLiteral("cuttings_v1.csv"));
      const QString csvNewPath = dir.filePath(QStringLiteral("cuttings_v2.csv"));
      QVERIFY(writeText(csvOldPath, csvText));
      QVERIFY(writeText(csvNewPath, QStringLiteral(
                                        "顶深,底深,岩性,描述\n"
                                        "80,120,白云岩,灰白色\n")));
      QVERIFY2(seedCuttings(cat, QStringLiteral("well-1"),
                            QStringLiteral("cut-old"), csvOldPath, &err, 1),
               qPrintable(err));
      QVERIFY2(seedCuttings(cat, QStringLiteral("well-1"),
                            QStringLiteral("cut-new"), csvNewPath, &err, 2),
               qPrintable(err));

      WellSectionWorkflow wf(&cat);
      QSignalSpy spy(&wf, &WellSectionWorkflow::sectionReady);
      wf.request({QStringLiteral("well-1")}, {});
      QCOMPARE(spy.size(), 1);
      const auto wells = spy[0][1].value<QVector<wellsection::Well>>();
      QCOMPARE(wells.size(), 1);
      QCOMPARE(wells[0].litho.size(), 1);
      QCOMPARE(wells[0].litho[0].litho, QStringLiteral("白云岩"));
      QCOMPARE(wells[0].litho[0].provenance,
               QStringLiteral("岩屑录井（cuttings_v2.csv）"));

      // 警告中包含多份提示、选用与落选文件名及版本号
      bool multiWarned = false;
      const QStringList warnings = spy[0][2].toStringList();
      for (const QString &w : warnings) {
        if (w.contains(QStringLiteral("多份岩屑录井数据")) &&
            w.contains(QStringLiteral("cuttings_v2.csv")) &&
            w.contains(QStringLiteral("cuttings_v1.csv"))) {
          multiWarned = true;
          break;
        }
      }
      QVERIFY2(multiWarned, "多份 cuttings 必须发出警告点名选用与落选版本");

      // 验证落选版本的 extra 记录
      const CatalogVersion oldVer = cat.currentVersion(QStringLiteral("cut-old"));
      QCOMPARE(oldVer.extra.value(QStringLiteral("cuttings_selection")).toString(),
               QStringLiteral("unselected"));
      QCOMPARE(oldVer.extra.value(QStringLiteral("unselected_superseded_by")).toString(),
               QStringLiteral("cuttings_v2.csv"));
    }

    // 同一资产上版本号更高的 PDF 派生件不能盖住岩屑表。
    {
      QTemporaryDir dir;
      QVERIFY(dir.isValid());
      DataCatalog cat;
      QString err;
      QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
      QVERIFY2(buildCatalog(cat, QDir(dir.path()), &err), qPrintable(err));
      const QString csvPath = dir.filePath(QStringLiteral("A1岩屑录井数据.csv"));
      QVERIFY(writeText(csvPath, csvText));
      QVERIFY2(seedCuttings(cat, QStringLiteral("well-1"),
                            QStringLiteral("cut-1"), csvPath, &err, 1),
               qPrintable(err));
      const QString pdfPath = dir.filePath(QStringLiteral("A1岩屑录井数据.pdf"));
      QVERIFY(writeText(pdfPath, QStringLiteral("%PDF-1.4")));
      CatalogVersion pdf;
      pdf.id = QStringLiteral("v-pdf");
      pdf.assetId = QStringLiteral("cut-1");
      pdf.versionNumber = 2;
      pdf.managed = false;
      pdf.path = pdfPath;
      pdf.fileName = QStringLiteral("A1岩屑录井数据.pdf");
      pdf.stage = QStringLiteral("DERIVED");
      QVERIFY2(cat.addVersion(pdf, &err), qPrintable(err));

      WellSectionWorkflow wf(&cat);
      QSignalSpy spy(&wf, &WellSectionWorkflow::sectionReady);
      wf.request({QStringLiteral("well-1")}, {});
      QCOMPARE(spy.size(), 1);
      const auto wells = spy[0][1].value<QVector<wellsection::Well>>();
      QCOMPARE(wells.size(), 1);
      QCOMPARE(wells[0].litho.size(), 2);
      QCOMPARE(wells[0].litho[0].litho, QStringLiteral("细砂岩"));
      QCOMPARE(wells[0].litho[0].provenance,
               QStringLiteral("岩屑录井（A1岩屑录井数据.csv）"));
    }
  }

  // 解释岩性段：catalog 资产 well_litho_intervals 按井 interpretation 链接
  // 消费（升序、按 wellId 匹配；空词面/逆序段跳过；无链接井留空走 GR 回落）。
  void lithoSegmentsAttached() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog cat;
    QString err;
    QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
    QVERIFY2(buildCatalog(cat, QDir(dir.path()), &err), qPrintable(err));

    const QString jsonPath = dir.filePath(QStringLiteral("well-litho.json"));
    QVERIFY(writeText(jsonPath, QStringLiteral(
                                    "{\"schema\":1,\"intervals\":["
                                    "{\"wellId\":\"well-1\",\"top\":100,\"base\":150,\"litho\":\"细砂岩\"},"
                                    "{\"wellId\":\"well-1\",\"top\":150,\"base\":200,\"litho\":\"泥岩\"},"
                                    "{\"wellId\":\"well-1\",\"top\":300,\"base\":280,\"litho\":\"逆序段\"},"
                                    "{\"wellId\":\"well-1\",\"top\":400,\"base\":420,\"litho\":\"  \"},"
                                    "{\"wellId\":\"well-9\",\"top\":1,\"base\":2,\"litho\":\"灰岩\"}"
                                    "]}")));
    CatalogAsset a;
    a.id = QStringLiteral("li-1");
    a.type = QStringLiteral("well_litho_intervals");
    a.format = QStringLiteral("json");
    a.displayName = QStringLiteral("well-litho.json");
    QVERIFY2(cat.addAsset(a, &err), qPrintable(err));
    CatalogVersion v;
    v.id = QStringLiteral("lv-1");
    v.assetId = a.id;
    v.managed = false;
    v.path = jsonPath;
    v.stage = QStringLiteral("DERIVED");
    v.versionNumber = 1;
    QVERIFY2(cat.addVersion(v, &err), qPrintable(err));
    // 方向 69：按井 interpretation 链接消费——无链接的资产不再全工程可见。
    EntityAssetLink link;
    link.entityType = QStringLiteral("well");
    link.entityId = QStringLiteral("well-1");
    link.assetId = a.id;
    link.role = QStringLiteral("interpretation");
    QVERIFY2(cat.addLink(link, &err), qPrintable(err));

    WellSectionWorkflow wf(&cat);
    QSignalSpy spy(&wf, &WellSectionWorkflow::sectionReady);
    wf.request({QStringLiteral("well-1"), QStringLiteral("well-2")}, {});
    QCOMPARE(spy.size(), 1);
    const auto wells = spy[0][1].value<QVector<wellsection::Well>>();
    QCOMPARE(wells.size(), 2);
    // well-1：两段有效（逆序/空词面跳过），升序、词面保真、来源标注。
    QCOMPARE(wells[0].litho.size(), 2);
    QCOMPARE(wells[0].litho[0].topMd, 100.0);
    QCOMPARE(wells[0].litho[0].litho, QStringLiteral("细砂岩"));
    QCOMPARE(wells[0].litho[1].litho, QStringLiteral("泥岩"));
    QVERIFY(wells[0].litho[1].baseMd > wells[0].litho[1].topMd);
    for (const auto &seg : wells[0].litho) {
      QCOMPARE(seg.source, wellsection::LithoSource::Interpreted);
      QVERIFY(seg.provenance.isEmpty()); // 老资产无 provenance → 不伪造
    }
    // well-2：无链接 → 空（视图回落 GR 推断；A 井资产不漏给 B 井）。
    QVERIFY(wells[1].litho.isEmpty());
    // 告警如实：两个无效段（逆序 + 空词面）计数点名。
    const QStringList warnings = spy[0][2].toStringList();
    bool counted = false;
    for (const QString &w : warnings)
      counted = counted || w.contains(QStringLiteral("2 个无效段"));
    QVERIFY2(counted, "无效段应进告警（回落不静默吞数据质量问题）");

    // 跨请求解析缓存：第二次请求结果一致，且解析告警不重复
    //（provider 缓存此前随请求实例销毁——重复读盘 + 每次重发告警）。
    spy.clear();
    wf.request({QStringLiteral("well-1"), QStringLiteral("well-2")}, {});
    QCOMPARE(spy.size(), 1);
    const auto wells2 = spy[0][1].value<QVector<wellsection::Well>>();
    QCOMPARE(wells2[0].litho.size(), 2);
    QCOMPARE(wells2[0].litho[0].litho, QStringLiteral("细砂岩"));
    QCOMPARE(wells2[0].litho[1].litho, QStringLiteral("泥岩"));
    QVERIFY(wells2[1].litho.isEmpty());
    for (const QString &w : spy[0][2].toStringList())
      QVERIFY2(!w.contains(QStringLiteral("个无效段")),
               qPrintable(QStringLiteral("缓存命中不得重复告警：") + w));

    // ---- 告警回归网（轮 2）：schema 不支持 / 文件读不了 → 告警 + 回落 ----
    const auto seedLithoAsset = [&dir](DataCatalog &c, const QString &assetId,
                                       const QString &path, int version,
                                       QString *e) {
      CatalogAsset a;
      a.id = assetId;
      a.type = QStringLiteral("well_litho_intervals");
      a.format = QStringLiteral("json");
      a.displayName = QStringLiteral("litho.json");
      if (!c.addAsset(a, e))
        return false;
      CatalogVersion v;
      v.id = QStringLiteral("v-") + assetId;
      v.assetId = a.id;
      v.managed = false;
      v.path = path;
      v.stage = QStringLiteral("DERIVED");
      v.versionNumber = version;
      if (!c.addVersion(v, e))
        return false;
      // 方向 69：消费走 interpretation 链接——种子资产必须挂到井上才可达。
      EntityAssetLink l;
      l.entityType = QStringLiteral("well");
      l.entityId = QStringLiteral("well-1");
      l.assetId = assetId;
      l.role = QStringLiteral("interpretation");
      return c.addLink(l, e);
    };
    {
      // schema 未知 → 拒读 + 告警；不挂任何段。
      QTemporaryDir d2;
      DataCatalog c2;
      QString e2;
      QVERIFY2(c2.open(d2.path(), &e2), qPrintable(e2));
      QVERIFY2(buildCatalog(c2, QDir(d2.path()), &e2), qPrintable(e2));
      const QString p2 = QDir(d2.path()).filePath(QStringLiteral("l2.json"));
      QVERIFY(writeText(p2, QStringLiteral(
                                "{\"schema\":2,\"intervals\":["
                                "{\"wellId\":\"well-1\",\"top\":1,\"base\":2,"
                                "\"litho\":\"灰岩\"}]}")));
      QVERIFY2(seedLithoAsset(c2, QStringLiteral("li-s"), p2, 1, &e2),
               qPrintable(e2));
      WellSectionWorkflow wf2(&c2);
      QSignalSpy spy2(&wf2, &WellSectionWorkflow::sectionReady);
      wf2.request({QStringLiteral("well-1")}, {});
      const auto ws2 = spy2[0][1].value<QVector<wellsection::Well>>();
      QVERIFY(ws2[0].litho.isEmpty());
      bool schemaWarned = false;
      for (const QString &w : spy2[0][2].toStringList())
        schemaWarned = schemaWarned || w.contains(QStringLiteral("schema"));
      QVERIFY2(schemaWarned, "schema 不支持要如实告警");
    }
    {
      // 版本路径指向不存在文件 → 读取失败告警 + 回落。
      QTemporaryDir d3;
      DataCatalog c3;
      QString e3;
      QVERIFY2(c3.open(d3.path(), &e3), qPrintable(e3));
      QVERIFY2(buildCatalog(c3, QDir(d3.path()), &e3), qPrintable(e3));
      QVERIFY2(seedLithoAsset(
                   c3, QStringLiteral("li-m"),
                   QDir(d3.path()).filePath(QStringLiteral("gone.json")), 1,
                   &e3),
               qPrintable(e3));
      WellSectionWorkflow wf3(&c3);
      QSignalSpy spy3(&wf3, &WellSectionWorkflow::sectionReady);
      wf3.request({QStringLiteral("well-1")}, {});
      const auto ws3 = spy3[0][1].value<QVector<wellsection::Well>>();
      QVERIFY(ws3[0].litho.isEmpty());
      bool readWarned = false;
      for (const QString &w : spy3[0][2].toStringList())
        readWarned = readWarned || w.contains(QStringLiteral("解释岩性资产读取失败"));
      QVERIFY2(readWarned, "读失败要如实告警（回落不是静默伪装）");
    }
  }

  // 方向 69 生产者→消费者闭环：welllogfacies 预测结果（伪结果直达
  // publishLithoAsset 缝，与 completed 信号同一条生产者路）落 catalog
  // DERIVED 资产 + per-well interpretation 链接 → 剖面按井链接消费：
  // A 井资产不漏给 B 井，段带来源标注（source/provenance）。
  void wellFaciesLithoAssetRoundTrip() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog cat;
    QString err;
    QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
    QVERIFY2(buildCatalog(cat, QDir(dir.path()), &err), qPrintable(err));

    WellComposite::ComprehensiveWellData data;
    data.wellName = QStringLiteral("A1");
    WellFaciesWorkflow faciesWf;
    faciesWf.setData(data);
    faciesWf.setCatalog(&cat); // projectDir 按 catalog 当前工程推导

    WellFaciesResult result;
    result.jobId = QStringLiteral("job-9");
    result.modelName = QStringLiteral("测试微相");
    result.modelVersion = QStringLiteral("v2");
    WellComposite::TextInterval iv1, iv2, bad;
    iv1.topDepth = 100.0f;
    iv1.bottomDepth = 150.0f;
    iv1.text = QStringLiteral("河口坝");
    iv2.topDepth = 150.0f;
    iv2.bottomDepth = 200.0f;
    iv2.text = QStringLiteral("席状砂");
    bad.topDepth = 300.0f;
    bad.bottomDepth = 280.0f; // 逆序 → 跳过
    bad.text = QStringLiteral("逆序段");
    result.intervals = {iv1, iv2, bad};
    const QString publishError = faciesWf.publishLithoAsset(result);
    QVERIFY2(publishError.isEmpty(), qPrintable(publishError));

    // DERIVED 资产登记 + per-well interpretation 链接。
    QVector<CatalogAsset> lithoAssets;
    for (const CatalogAsset &a : cat.assets())
      if (a.type == QLatin1String("well_litho_intervals"))
        lithoAssets << a;
    QCOMPARE(lithoAssets.size(), 1);
    bool linked = false;
    for (const EntityAssetLink &l :
         cat.linksForEntity(QStringLiteral("well-1")))
      linked = linked || (l.assetId == lithoAssets.first().id &&
                          l.role == QLatin1String("interpretation"));
    QVERIFY2(linked, "登记后必须挂 per-well interpretation 链接");

    // schema 字段断言（生产者契约逐字段）。
    const CatalogVersion cv = cat.currentVersion(lithoAssets.first().id);
    QFile f(DataCatalog::resolvedVersionPath(dir.path(), cv));
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
    QCOMPARE(root.value(QStringLiteral("schema")).toInt(), 1);
    const QJsonObject prov =
        root.value(QStringLiteral("provenance")).toObject();
    QCOMPARE(prov.value(QStringLiteral("source")).toString(),
             QStringLiteral("welllogfacies"));
    QCOMPARE(prov.value(QStringLiteral("modelName")).toString(),
             QStringLiteral("测试微相"));
    QCOMPARE(prov.value(QStringLiteral("modelVersion")).toString(),
             QStringLiteral("v2"));
    QCOMPARE(prov.value(QStringLiteral("jobId")).toString(),
             QStringLiteral("job-9"));
    const QJsonArray intervals = root.value(QStringLiteral("intervals")).toArray();
    QCOMPARE(intervals.size(), 2); // 逆序段被生产者跳过
    QCOMPARE(intervals[0].toObject().value(QStringLiteral("wellId")).toString(),
             QStringLiteral("well-1"));
    QCOMPARE(intervals[0].toObject().value(QStringLiteral("top")).toDouble(),
             100.0);
    QCOMPARE(intervals[0].toObject().value(QStringLiteral("litho")).toString(),
             QStringLiteral("河口坝"));

    // 消费面：按井链接——A 井资产不漏给 B 井，段带 source/provenance。
    WellSectionWorkflow wf(&cat);
    QSignalSpy spy(&wf, &WellSectionWorkflow::sectionReady);
    wf.request({QStringLiteral("well-1"), QStringLiteral("well-2")}, {});
    QCOMPARE(spy.size(), 1);
    const auto wells = spy[0][1].value<QVector<wellsection::Well>>();
    QCOMPARE(wells.size(), 2);
    QCOMPARE(wells[0].litho.size(), 2);
    QCOMPARE(wells[0].litho[0].litho, QStringLiteral("河口坝"));
    QCOMPARE(wells[0].litho[0].source,
             wellsection::LithoSource::Interpreted);
    QCOMPARE(wells[0].litho[0].provenance,
             QStringLiteral("welllogfacies 测试微相 v2"));
    QVERIFY2(wells[1].litho.isEmpty(),
             "B 井无链接：A 井资产不得漏给 B 井（GR 回落是正常态）");

    // 诚实面：未绑定 catalog / 井名未唯一解析 → 不写资产，如实原因。
    WellFaciesWorkflow unbound;
    unbound.setData(data);
    QVERIFY(!unbound.publishLithoAsset(result).isEmpty());
    WellComposite::ComprehensiveWellData ghost;
    ghost.wellName = QStringLiteral("NO-SUCH-WELL");
    WellFaciesWorkflow ghostWf;
    ghostWf.setData(ghost);
    ghostWf.setCatalog(&cat);
    QVERIFY(!ghostWf.publishLithoAsset(result).isEmpty());
    QVector<CatalogAsset> after;
    for (const CatalogAsset &a : cat.assets())
      if (a.type == QLatin1String("well_litho_intervals"))
        after << a;
    QCOMPARE(after.size(), 1); // 两次失败都没多写资产
  }

  // 栅状图多节：sectionIds 发现 + remove 收尾（条数收缩清尾行）。
  void fenceStoreSections() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath = QDir(dir.path()).filePath(QStringLiteral(
        "f.project.sqlite"));
    metadata::WellSectionStore store(dbPath);
    QString err;
    QVERIFY2(store.open(&err), qPrintable(err));
    store.save(QStringLiteral("default"), {QStringLiteral("well-1")}, {},
               wellsection::DepthDomain::MD, std::nullopt, &err);
    store.save(QStringLiteral("fence-1"), {QStringLiteral("well-1"),
                                           QStringLiteral("well-2")},
               {}, wellsection::DepthDomain::MD, std::nullopt, &err);
    store.save(QStringLiteral("fence-2"), {QStringLiteral("well-3")}, {},
               wellsection::DepthDomain::MD, std::nullopt, &err);
    const QStringList ids = store.sectionIds(&err);
    QCOMPARE(ids, QStringList({QStringLiteral("default"),
                               QStringLiteral("fence-1"),
                               QStringLiteral("fence-2")}));
    QVERIFY(store.remove(QStringLiteral("fence-2"), &err));
    const QStringList after = store.sectionIds(&err);
    QVERIFY(!after.contains(QStringLiteral("fence-2")));
    QCOMPARE(store.load(QStringLiteral("fence-2"), &err).version, 0);
    QVERIFY(store.remove(QStringLiteral("fence-2"), &err)); // 无该节幂等
  }

  void workbenchCalibration() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog cat;
    QString err;
    QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
    QVERIFY2(buildCatalog(cat, QDir(dir.path()), &err), qPrintable(err));
    SectionWorkbench wb(&cat);
    QVERIFY2(wb.setCalibration(QStringLiteral("well-2"), true, 2000, -10,
                             &err),
             qPrintable(err));
    WellSectionWorkflow wf(&cat);
    wf.setSectionWorkbench(&wb);
    QSignalSpy spy(&wf, &WellSectionWorkflow::sectionReady);
    wf.request({"well-2", "well-1"}, {});
    QCOMPARE(spy.size(), 1);
    const auto wells = spy[0][1].value<QVector<wellsection::Well>>();
    QVERIFY(wells[0].timeDepth.has_value()); // well-2 常速校正
    QCOMPARE(wells[0].timeDepth->status, QStringLiteral("常速校正"));
    QCOMPARE(wells[0].timeDepth->shiftMs, -10.0);
    QCOMPARE(wells[0].timeDepth->twtAt(500), 490.0); // v=2000 → md=ms, −10
    QVERIFY(wells[1].timeDepth.has_value());
    QCOMPARE(wells[1].timeDepth->status, QStringLiteral("时深表"));
  }

  void asyncSupersededRequest() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog cat;
    QString err;
    QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
    QVERIFY2(buildCatalog(cat, QDir(dir.path()), &err), qPrintable(err));
    PaleoTaskService tasks;
    WellSectionWorkflow wf(&cat);
    wf.setTaskService(&tasks);
    QSignalSpy spy(&wf, &WellSectionWorkflow::sectionReady);
    const int g1 = wf.request({"well-1", "well-2"}, {"GR", "RT"});
    const int g2 = wf.request({"well-1"}, {"RT"});
    QVERIFY(g2 > g1);
    QTRY_VERIFY_WITH_TIMEOUT(spy.size() == 1, 10000);
    QCOMPARE(spy.size(), 1); // 被顶替的请求不再发射
    QCOMPARE(spy[0][0].toInt(), g2);
    const auto wells = spy[0][1].value<QVector<wellsection::Well>>();
    QCOMPARE(wells.size(), 1);
    QCOMPARE(wells[0].id, QString("well-1"));
    QVERIFY(wells[0].curve("RT"));
    QVERIFY(!wells[0].curve("GR")); // 只取了 RT
  }

  // #128：同步/早退路径在 request()/requestSeismic() 返回之前就 emit——
  // 接收方必须能在发射当下判定「这是当前代」。壳层据 currentGeneration()
  // 过滤（旧壳层用返回值赋给 lastGen，同步那一发被当陈旧丢掉）。
  void generationIsCurrentAtSyncEmit() {
    DataCatalog cat;
    WellSectionWorkflow wf(&cat);
    bool sectionCurrent = false, seismicCurrent = false;
    int sectionHits = 0, seismicHits = 0;
    connect(&wf, &WellSectionWorkflow::sectionReady, this,
            [&](int gen, const QVector<wellsection::Well> &, const QStringList &) {
              ++sectionHits;
              sectionCurrent = gen == wf.currentGeneration();
            });
    connect(&wf, &WellSectionWorkflow::seismicReady, this,
            [&](int gen, const wellsection::SeismicStrip &) {
              ++seismicHits;
              seismicCurrent = gen == wf.currentSeismicGeneration();
            });
    const int g = wf.request({QStringLiteral("nope")}, {});
    QCOMPARE(sectionHits, 1); // 无任务服务 → 同步发射
    QVERIFY(sectionCurrent);
    QCOMPARE(g, wf.currentGeneration());
    const auto wells = QVector<wellsection::Well>{
        gridWell(QStringLiteral("A1"), 1000, 2000, true),
        gridWell(QStringLiteral("A2"), 1001, 2000, true)};
    wf.requestSeismic(wells, {}); // 无体 → 早退同步发射
    QCOMPARE(seismicHits, 1);
    QVERIFY(seismicCurrent);
    // cancel()（工程切换 #124）作废两条当前代。
    const int sg = wf.currentSeismicGeneration();
    wf.cancel();
    QVERIFY(wf.currentGeneration() != g);
    QVERIFY(wf.currentSeismicGeneration() != sg);
    disconnect(&wf, nullptr, this, nullptr);
  }

  void seismicStatusPaths() {
    DataCatalog cat;
    WellSectionWorkflow wf(&cat);
    const auto wells = QVector<wellsection::Well>{
        gridWell(QStringLiteral("A1"), 1000, 2000, true),
        gridWell(QStringLiteral("A2"), 1001, 2000, true)};
    QSignalSpy spy(&wf, &WellSectionWorkflow::seismicReady);
    // No selected source: explicit reason, synchronous delivery.
    int g = wf.requestSeismic(wells, {});
    QCOMPARE(spy.size(), 1);
    QCOMPARE(spy[0][0].toInt(), g);
    auto strip = spy[0][1].value<wellsection::SeismicStrip>();
    QCOMPARE(strip.status, QStringLiteral("未选择数据服务中的地震体"));
    QCOMPARE(strip.gaps.size(), 1);
    QCOMPARE(strip.gaps[0].reason, strip.status);
    // Source selection failure is preserved.
    strip = {};
    WellSectionWorkflow::SeismicSource src;
    src.status=QStringLiteral("请选择地震体");
    wf.requestSeismic(wells, src);
    QCOMPARE(spy.size(), 2);
    QCOMPARE(spy[1][1].value<wellsection::SeismicStrip>().status,
             QStringLiteral("请选择地震体"));
    // 无地震任务服务 → 服务不可用。
    src.path=QStringLiteral("selected.sgy");
    wf.requestSeismic(wells, src);
    QCOMPARE(spy.size(), 3);
    QCOMPARE(spy[2][1].value<wellsection::SeismicStrip>().status,
             QStringLiteral("地震任务服务不可用"));
    // 单井 → 空缝集。
    wf.requestSeismic({wells.first()}, src);
    QCOMPARE(spy.size(), 4);
    QVERIFY(spy[3][1].value<wellsection::SeismicStrip>().gaps.isEmpty());
  }

  void seismicGapReasons() {
    DataCatalog cat;
    WellSectionWorkflow wf(&cat);
    PaleoTaskService tasks;
    seismic::SeismicTaskService seismic(&tasks);
    wf.setSeismicTaskService(&seismic);
    WellSectionWorkflow::SeismicSource src;
    src.path=QStringLiteral("selected.sgy");

    wellsection::Well noCoords = sectionWell(QStringLiteral("NC"), qQNaN(),
                                             qQNaN(), true);
    auto unknown=gridWell(QStringLiteral("UNKNOWN"),1000,2000,true);
    unknown.timeDepth->timeReference.clear();
    auto other=gridWell(QStringLiteral("OTHER"),1000,2000,true);
    other.timeDepth->timeReference=QStringLiteral("MSL");
    // 装配层知道原因（服务拒绝/坏表/Petrel 拒收）→ 缝隙原因细化，不误报「缺少」。
    auto unavail=gridWell(QStringLiteral("UT"),1004,2000,false);
    unavail.timeDepthStatus=QStringLiteral("时深关系的深度单位、时间单位、单/双程或时间基准尚未确认");
    const QVector<wellsection::Well> wells = {
        gridWell(QStringLiteral("G1"), 1000, 2000, true),
        noCoords,
        gridWell(QStringLiteral("G3"), 1001, 2000, true),
        gridWell(QStringLiteral("NT"), 1002, 2000, false),
        gridWell(QStringLiteral("G5"), 1003, 2000, true),
        unknown,
        gridWell(QStringLiteral("G7"), 1001, 2001, true),
        other,
        unavail,
    };
    QSignalSpy spy(&wf, &WellSectionWorkflow::seismicReady);
    wf.requestSeismic(wells, src);
    QCOMPARE(spy.size(), 1); // 全部缝出原因 → 同步发射
    const auto strip = spy[0][1].value<wellsection::SeismicStrip>();
    QCOMPARE(strip.gaps.size(), 8);
    QCOMPARE(strip.gaps[0].reason, QStringLiteral("NC 缺少井口坐标"));
    QCOMPARE(strip.gaps[1].reason, QStringLiteral("NC 缺少井口坐标"));
    QCOMPARE(strip.gaps[2].reason, QStringLiteral("NT 缺少时深关系"));
    QCOMPARE(strip.gaps[3].reason, QStringLiteral("NT 缺少时深关系"));
    QVERIFY(strip.gaps[4].reason.contains(QStringLiteral("基准尚未确认")));
    QVERIFY(strip.gaps[5].reason.contains(QStringLiteral("基准尚未确认")));
    QVERIFY(strip.gaps[6].reason.contains(QStringLiteral("基准不一致")));
    QVERIFY(strip.gaps[7].reason.startsWith(QStringLiteral("UT 时深不可用：")));
    QVERIFY(strip.gaps[7].reason.contains(QStringLiteral("尚未确认")));
    QVERIFY(!strip.anyValid());
  }

  void seismicExtractionAndSupersede() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString sgy = dir.filePath(QStringLiteral("grid.sgy"));
    QVERIFY(writeSegy(sgy));
    paleo::data::DataService data;std::string serr;
    const auto project=dir.filePath("area");QVERIFY2(registerSeismic(project,sgy,data,serr),serr.c_str());
    const auto cleanup=qScopeGuard([&]{paleo::area_model::unregisterProject(&data);});
    PaleoTaskService tasks;
    seismic::SeismicTaskService seismic(&tasks);
    DataCatalog cat;
    WellSectionWorkflow wf(&cat);
    wf.setSeismicTaskService(&seismic);
    WellSectionWorkflow::SeismicSource src;
    src.path=sgy;
    QString sourceError;QCOMPARE(paleo::seismicProjectSource(project,{},&sourceError),sgy);
    const QVector<wellsection::Well> wells = {
        gridWell(QStringLiteral("A1"), 1000, 2000, true),
        gridWell(QStringLiteral("A2"), 1003, 2000, true)};
    QSignalSpy spy(&wf, &WellSectionWorkflow::seismicReady);
    const int g1 = wf.requestSeismic(wells, src);
    const int g2 = wf.requestSeismic(wells, src);
    QVERIFY(g2 > g1);
    QTRY_VERIFY_WITH_TIMEOUT(spy.size() == 1, 15000);
    QCOMPARE(spy.size(), 1); // 被顶替的请求不再发射
    QCOMPARE(spy[0][0].toInt(), g2);
    const auto strip = spy[0][1].value<wellsection::SeismicStrip>();
    QVERIFY(strip.status.isEmpty());
    QVERIFY(strip.anyValid());
    QCOMPARE(strip.gaps.size(), 1);
    const auto &gap = strip.gaps[0];
    QVERIFY(gap.valid());
    QVERIFY(gap.columns >= 2);
    QCOMPARE(gap.samples, 64);
    QCOMPARE(gap.startMs, 50.0);
    QCOMPARE(gap.stepMs, 2.0); // 2000us
    QVERIFY(strip.clip > 0.0f);
    // #1380：精确命中样点不参插值——邻样 NaN 不得涂掉有效样
    {
      wellsection::SeismicGap unit;
      unit.columns = 1; unit.samples = 4; unit.startMs = 100.0; unit.stepMs = 2.0;
      const float nanv = std::numeric_limits<float>::quiet_NaN();
      unit.values = {5.0f, nanv, 7.0f, 8.0f};
      QVERIFY(unit.valid());
      QCOMPARE(unit.sampleAt(0.0, 100.0), 5.0f);  // 精确命中样 0，邻样 NaN 不参与
      QCOMPARE(unit.sampleAt(0.0, 104.0), 7.0f);  // 精确命中样 2（前一样 NaN）
      QCOMPARE(unit.sampleAt(0.0, 106.0), 8.0f);  // 末样 r0==r1 边界
      QVERIFY(!std::isfinite(unit.sampleAt(0.0, 101.0))); // 真插值且 NaN 参与 → nan
      QVERIFY(!std::isfinite(unit.sampleAt(0.0, 102.0))); // NaN 样本身
    }
    QVERIFY(std::isfinite(gap.sampleAt(0.0, 50.0)));
    QVERIFY(std::isfinite(gap.sampleAt(1.0, 50.0)));
    QVERIFY(std::abs(gap.sampleAt(0.,50.))<1e-6); // first sample, not reversed texture row
    QVERIFY(std::abs(gap.sampleAt(1.,50.)-std::sin(3.f))<1e-6);
    QVERIFY(std::abs(gap.sampleAt(0.,176.)-std::sin(63*.4f))<1e-6);
    QVERIFY(!std::isfinite(gap.sampleAt(0.,48.)));
    QCOMPARE(gap.columnDistancesM.front(),0.);QCOMPARE(gap.columnDistancesM.back(),300.);
    QVERIFY(!std::filesystem::exists(seismic::SgyIndexCache::CachePathFor(paleo::toFsPath(sgy))));
    // Reverse well order keeps source time orientation and reverses horizontal endpoints.
    spy.clear();wf.requestSeismic({wells[1],wells[0]},src);QTRY_COMPARE_WITH_TIMEOUT(spy.size(),1,15000);
    const auto reversed=spy[0][1].value<wellsection::SeismicStrip>().gaps[0];
    QVERIFY(reversed.valid());QVERIFY(std::abs(reversed.sampleAt(0.,50.)-std::sin(3.f))<1e-6);
    QVERIFY(std::abs(reversed.sampleAt(1.,50.))<1e-6);
    // Mismatched volume/checkshot datum is rejected by the data service bridge.
    std::vector<paleo::data::DataEntry> volumes;QVERIFY(data.listData("volumes",0,volumes,serr));
    paleo::data::SeismicVolume metadata;QVERIFY(data.readVolume(volumes[0].id,metadata,serr));
    metadata.sampling.timeReference="MSL";QVERIFY(data.saveVolume(volumes[0].id,metadata,serr));
    spy.clear();wf.requestSeismic(wells,src);QTRY_COMPARE_WITH_TIMEOUT(spy.size(),1,15000);
    const auto invalid=spy[0][1].value<wellsection::SeismicStrip>();
    QVERIFY(!invalid.anyValid());QVERIFY(invalid.status.contains(QStringLiteral("时间基准")));
  }

  void modelCheckshotsAlignWellDepthToSeismicSamples() {
    QTemporaryDir dir;const auto project=dir.filePath("project"),file=dir.filePath("grid.sgy");
    QVERIFY(writeSegy(file));paleo::data::DataService data;std::string error;
    QVERIFY2(registerSeismic(project,file,data,error),error.c_str());
    const auto cleanup=qScopeGuard([&]{paleo::area_model::unregisterProject(&data);});
    const auto tdFile=dir.filePath("checkshots.dat");const QByteArray content("synthetic source: declared MD, datum SRD\n");
    QVERIFY(writeText(tdFile,QString::fromUtf8(content)));
    paleo::data::ParsedFile model;model.kind="time_depth";model.status="parsed";
    for(int well=0;well<2;++well) {
      paleo::data::WellDataset w;w.wellInfo.wellName=well?"A2":"A1";
      w.wellInfo.wellheadX=0;w.wellInfo.wellheadY=well?300:0;
      w.wellInfo.coordinateSystem="EPSG:32650";w.wellInfo.coordinateUnit="m";
      paleo::data::TimeDepthTable td;td.depthInfo.depthType="MD";td.timeReference="SRD";
      td.depthInfo.depthUnit=well?"m":"ft";td.timeUnit=well?"ms":"s";td.timeType=well?"TWT":"OWT";
      td.depthTimePairs=well?std::vector<paleo::data::TimeDepthPoint>{{1000,80},{2000,180}}:
          std::vector<paleo::data::TimeDepthPoint>{{1000/.3048,.03},{2000/.3048,.08}};
      w.timeDepthRelations.push_back(td);
      if(!well){auto tvd=td;tvd.depthInfo.depthType="TVD";tvd.depthInfo.depthUnit="m";tvd.timeUnit="ms";tvd.timeType="TWT";
        tvd.depthTimePairs={{900,60},{1800,160}};w.timeDepthRelations.push_back(tvd);}
      model.wells.push_back(w);
    }
    long long source=0;const auto path=tdFile.toUtf8().toStdString();
    const auto hash=QCryptographicHash::hash(content,QCryptographicHash::Sha256).toHex().toStdString();
    QVERIFY2(data.importPreparedFile(path,path,path,hash,model,source,error),error.c_str());
    DataCatalog cat;QString detail;QVERIFY2(cat.open(project,&detail),qPrintable(detail));
    QVERIFY(addEntity(cat,"one","A1",true,0,0,2000));QVERIFY(addEntity(cat,"two","A2",true,0,300,2000));
    QVERIFY(addFileLink(cat,"one","time_depth","td-one",tdFile,"time_depth",&detail));
    QVERIFY(addFileLink(cat,"two","time_depth","td-two",tdFile,"time_depth",&detail));
    ProjectDataFacade facade;facade.setCatalog(&cat,project);
    const auto rows=facade.tdTableFor("one");QCOMPARE(rows.size(),2);
    QVERIFY(std::abs(rows[0].md-1000)<1e-8);QCOMPARE(rows[0].timeMs,60.);QCOMPARE(rows[1].timeMs,160.);
    QCOMPARE(rows[0].timeReference,QString("SRD"));
    QCOMPARE(rows[0].tvd,900.);QCOMPARE(rows[1].tvd,1800.);
    SectionWorkbench workbench(&cat);QVERIFY(workbench.setCalibration("one",false,2500,10,&detail));
    QVERIFY(workbench.setCalibration("two",false,2500,-10,&detail));
    PaleoTaskService tasks;seismic::SeismicTaskService seismic(&tasks);WellSectionWorkflow workflow(&cat);
    workflow.setSectionWorkbench(&workbench);workflow.setSeismicTaskService(&seismic);
    QSignalSpy wellsReady(&workflow,&WellSectionWorkflow::sectionReady);workflow.request({"one","two"},{});
    QCOMPARE(wellsReady.size(),1);const auto wells=wellsReady[0][1].value<QVector<wellsection::Well>>();
    QCOMPARE(wells.size(),2);QVERIFY(wells[0].timeDepth);QVERIFY(wells[1].timeDepth);
    QCOMPARE(wells[0].timeDepth->twtAt(1500),120.);QCOMPARE(wells[1].timeDepth->twtAt(1500),120.);
    QVERIFY(!std::isfinite(wells[0].timeDepth->twtAt(900))); // no extrapolation
    QSignalSpy seismicReady(&workflow,&WellSectionWorkflow::seismicReady);
    workflow.requestSeismic(wells,workflow.seismicSource());QTRY_COMPARE_WITH_TIMEOUT(seismicReady.size(),1,15000);
    const auto strip=seismicReady[0][1].value<wellsection::SeismicStrip>();QVERIFY2(strip.anyValid(),qPrintable(strip.status));
    const auto& gap=strip.gaps[0];
    QVERIFY(std::abs(gap.sampleAt(0,wells[0].timeDepth->twtAt(1500))-std::sin(14.f))<1e-6);
    QVERIFY(std::abs(gap.sampleAt(1,wells[1].timeDepth->twtAt(1500))-std::sin(17.f))<1e-6);
    auto incompatible=wells;incompatible[1].timeDepth->timeReference="MSL";seismicReady.clear();
    workflow.requestSeismic(incompatible,workflow.seismicSource());QTRY_COMPARE(seismicReady.size(),1);
    const auto refused=seismicReady.first()[1].value<wellsection::SeismicStrip>();QVERIFY(!refused.anyValid());
    QVERIFY(refused.gaps.first().reason.contains(QStringLiteral("基准不一致")));
  }

  void nativeMdWellsRemainSelectableAndLoadStoredCurveGroups(){
    QTemporaryDir dir;const auto project=dir.filePath("project"),raw=dir.filePath("native.xml");
    paleo::data::DataService ds;std::string error;QVERIFY(ds.createProject(paleo::area_model::directory(project).toStdString(),"native",error));
    QVERIFY(writeText(raw,"synthetic"));paleo::data::ParsedFile parsed;parsed.kind="test";parsed.status="parsed";
    for(int i=0;i<2;++i){
      paleo::data::WellDataset well;well.wellInfo.wellName=i?"N2":"N1";well.wellInfo.wellheadX=i*100.;well.wellInfo.wellheadY=0.;
      paleo::data::LogSet log;log.logSetName="main";log.depthInfo.depthType="MD";log.depthInfo.depthUnit="m";
      log.samplingAxis.depthValues={1000,1500,2000};log.logCurves.push_back({"GR","API",{10,20,30},{}});well.wellbore.logSets.push_back(log);
      log.logSetName="second";log.logCurves={{"RT","ohm.m",{1,2,3},{}}};well.wellbore.logSets.push_back(log);
      paleo::data::TimeDepthTable td;td.depthInfo.depthType="MD";td.depthInfo.depthUnit="m";td.timeType="TWT";
      td.timeUnit="ms";td.timeReference=i?"":"SRD";td.depthTimePairs={{1000,80},{2000,180}};well.timeDepthRelations.push_back(td);parsed.wells.push_back(well);
    }
    long long source=0;QVERIFY(ds.importPreparedFile(raw.toStdString(),raw.toStdString(),raw.toStdString(),
      QCryptographicHash::hash("synthetic",QCryptographicHash::Sha256).toHex().toStdString(),parsed,source,error));
    std::vector<paleo::data::WellSummary> native;QVERIFY(ds.listWells(native,error));DataCatalog catalog;QString detail;QVERIFY(catalog.open(project,&detail));
    for(const auto &well:native){CatalogEntity entity;entity.id=QString::fromStdString(well.name);entity.name=entity.id;entity.entityType="well";
      entity.hasSurface=true;entity.surfaceX=entity.id=="N1"?0:100;entity.surfaceY=0;entity.coordinateStatus="ok";entity.td=2000;
      entity.extra={{"areaModelWellId",qlonglong(well.id)},{"wellHasCurveData",true}};QVERIFY(catalog.addEntity(entity,&detail));}
    QVERIFY(QFile::remove(raw)); // Stored native records remain usable without path parsing or registry aliases.
    WellSectionWorkflow workflow(&catalog);const auto choices=workflow.wellChoices();QCOMPARE(choices.size(),2);
    QVERIFY(choices.last().alignmentStatus.contains(QStringLiteral("有时深")));
    QCOMPARE(workflow.availableMnemonics({"N1","N2"}),(QStringList{"GR","RT"}));
    QSignalSpy loaded(&workflow,&WellSectionWorkflow::sectionReady);workflow.request({"N1","N2"},{"GR"});QCOMPARE(loaded.size(),1);
    const auto wells=loaded.first()[1].value<QVector<wellsection::Well>>();QCOMPARE(wells.size(),2);
    QCOMPARE(wells[0].curves.first().values,(QVector<float>{10,20,30}));QCOMPARE(wells[1].curves.first().depths,(QVector<float>{1000,1500,2000}));
    QVERIFY(wells[0].timeDepth);QCOMPARE(wells[0].timeDepth->twtAt(1500),130.);QVERIFY(!wells[1].timeDepth);
    QVERIFY(!wells[1].timeDepthStatus.isEmpty());
    SectionWorkbench workbench(&catalog);QCOMPARE(workbench.wells().size(),2);
    const auto overlay=workbench.sectionWells();QCOMPARE(overlay.size(),size_t(2));QVERIFY(!overlay.front().curves.empty());
    QCOMPARE(overlay.front().curves.front().twtMs[1],130.);
    QCOMPARE(overlay.back().wellId,QStringLiteral("N2"));
    QVERIFY(overlay.back().curves.empty());
    QVERIFY(!overlay.back().mdTimeDepth);
    QVERIFY(!overlay.back().alignmentStatus.isEmpty());
    SectionWorkbench::PreviewData preview;bool ready=false;
    workbench.requestPreviewData([&](const auto &value){preview=value;ready=true;});QTRY_VERIFY(ready);
    QCOMPARE(preview.wells.size(),2);QCOMPARE(preview.sectionWells.size(),size_t(2));
    QVERIFY(preview.sectionWells.back().curves.empty());
  }

  // ---- 时深口径确认（HY 验收 2026-10-31：Merge_TDR 型来源解锁链路）----
  // 未声明时间口径的 Petrel checkshots（负时间、无单位/基准）按原值入库为
  // review——消费端如实拒绝（「尚未确认」）；人工确认（ms/TWT/MSL、符号取反）
  // 经工区数据服务整来源落库后，同一井的 tdTableFor 交付确认口径下的正时间。
  void confirmTimeDepthSemanticsUnblocksModelCheckshots() {
    QTemporaryDir dir;const auto project=dir.filePath("project");
    paleo::data::DataService data;std::string error;
    QVERIFY2(data.createProject(paleo::area_model::directory(project).toUtf8().toStdString(),"confirm",error)||
             data.openProject(paleo::area_model::directory(project).toUtf8().toStdString(),error),error.c_str());
    QVERIFY(data.setProjectCrs("EPSG:32650","m",error));
    const auto tdFile=dir.filePath("Merge_TDR");
    // 首行海拔 +50（海平面以上）：确认 negated 口径后时间为负（-35）——
    // 地震时间域外，建表须裁掉，不因此整表拒（HZ19-6-1d/DT_ALL 实例）。
    QVERIFY(writeText(tdFile,QString::fromUtf8(
        "# Petrel checkshots format\n# Unit in depth: m\nVERSION 1\nBEGIN HEADER\nX\nY\nZ\n"
        "TWT picked\nMD\nWell\nEND HEADER\n"
        "1 2 50 35 0 \"A1\"\n1 2 -100 -50 110 \"A1\"\n1 2 -200 -100 210 \"A1\"\n")));
    paleo::data::ImportReport report;
    QVERIFY2(data.importFile(tdFile.toUtf8().toStdString(),{},report,error),error.c_str());
    paleo::area_model::registerProject(project,&data);
    const auto cleanup=qScopeGuard([&]{paleo::area_model::unregisterProject(&data);});
    DataCatalog cat;QString detail;QVERIFY2(cat.open(project,&detail),qPrintable(detail));
    QVERIFY(addEntity(cat,"one","A1",true,0,0,210));
    QVERIFY(addEntity(cat,"two","A9",true,0,300,210));
    QVERIFY(addFileLink(cat,"one","time_depth","td-one",tdFile,"time_depth",&detail));
    const auto lasFile=dir.filePath("a1.las");
    QVERIFY(writeText(lasFile,QStringLiteral("~WELL\nWELL: A1\n~CURVE\nDEPT DEPT\n~A\n100 1\n")));
    QVERIFY(addFileLink(cat,"one","well_log","log-one",lasFile,"well_log",&detail));
    // 模型井 A1 补曲线（井号/深度表）——就绪口径的曲线位走工区模型
    //（wellHasCurveData extra），legacy LAS 链接不喂模型井。
    const auto curvesCsv=dir.filePath("logs.csv");
    QVERIFY(writeText(curvesCsv,QString::fromUtf8("井号,深度,GR\nA1,1000,55.5\nA1,1010,56.5\n")));
    QVERIFY2(data.importFile(curvesCsv.toUtf8().toStdString(),{},report,error),error.c_str());
    // two = legacy 双全井（曲线链接 + 固定列序时深链接，无模型）——覆盖
    // 就绪表的 legacy 兜底分支。
    const auto a9Td=dir.filePath("a9_td.dat");
    QVERIFY(writeText(a9Td,QStringLiteral(
        "#TimeDepth File From SMI\n# Well : A9\n"
        "#TIME            TVDSS            TVD            MD\n"
        "100.000          -1000.000        1000.000       1000.000\n"
        "200.000          -2000.000        2000.000       2000.000\n")));
    QVERIFY(addFileLink(cat,"two","time_depth","td-two",a9Td,"time_depth",&detail));
    QVERIFY(addFileLink(cat,"two","well_log","log-two",lasFile,"well_log",&detail));
    // three = 混排表回归（HZ19-3-2 型）：三行中一处时间回落（确认后 110→50、150→80、
    // 210→70）。此前装配 setCheckshots 整表拒、就绪层同步拒；但导入期建框架早已按
    // "剔除回落点"用同一张表生成了地震层位道——同一张表两边结论相反。现在装配、就绪
    // 与导入期共用 TimeDepthModel::normalizeCheckshots：回落点剔除后建严格表，剔除数如实
    // 报出，就绪与装配一致。
    const auto dirtyFile=dir.filePath("Dirty_TDR");
    QVERIFY(writeText(dirtyFile,QString::fromUtf8(
        "# Petrel checkshots format\n# Unit in depth: m\nVERSION 1\nBEGIN HEADER\nX\nY\nZ\n"
        "TWT picked\nMD\nWell\nEND HEADER\n"
        "1 2 -100 -50 110 \"A7\"\n"
        "1 2 -150 -80 150 \"A7\"\n"
        "1 2 -200 -70 210 \"A7\"\n")));
    QVERIFY2(data.importFile(dirtyFile.toUtf8().toStdString(),{},report,error),error.c_str());
    QVERIFY(addEntity(cat,"three","A7",true,0,600,210));
    QVERIFY(addFileLink(cat,"three","time_depth","td-three",dirtyFile,"time_depth",&detail));
    ProjectDataFacade facade;facade.setCatalog(&cat,project);
    // 确认前：元数据门拒绝（不猜单位/基准），诊断可行动。
    QVERIFY(facade.tdTableFor("one").isEmpty());
    QVERIFY(facade.lastError().contains(QStringLiteral("时深关系存在")));
    // 就绪口径：模型井曲线在、时深未确认 → 不就绪；legacy 双全井即就绪
    //（覆盖兜底分支）。
    const auto readinessBefore=paleo::analysisReadiness(&cat,project);
    QVERIFY(readinessBefore.value("one").hasCurves);
    QVERIFY(readinessBefore.value("one").hasTimeDepth);
    QVERIFY(!readinessBefore.value("one").tdUsable);
    QVERIFY(!readinessBefore.value("one").analysisReady());
    QVERIFY(readinessBefore.value("two").analysisReady());
    QVERIFY(readinessBefore.value("two").hasTimeDepth);
    // 校验面：单位/单双程/基准逐项拒绝，未挂链井如实报错。
    QString confirmError;
    QVERIFY(!facade.confirmTimeDepthSemantics("one","ns","TWT","MSL",true,&confirmError));
    QVERIFY(!facade.confirmTimeDepthSemantics("one","ms","TWT","",true,&confirmError));
    QVERIFY(!facade.confirmTimeDepthSemantics("no-such-well","ms","TWT","MSL",true,&confirmError));
    QVERIFY(confirmError.contains(QStringLiteral("时深资产")));
    QVERIFY2(facade.confirmTimeDepthSemantics("one","ms","TWT","MSL",true,&confirmError),
             qPrintable(confirmError));
    // 脏井也走确认（元数据门应通过）——回落点剔除后仍剩两点，可建严格表。
    QVERIFY2(facade.confirmTimeDepthSemantics("three","ms","TWT","MSL",true,&confirmError),
             qPrintable(confirmError));
    // 确认后：同井表读取交付确认口径（浅表负时间原样、域内正时间）+ 确认基准
    //（原始库值不动由服务侧测试覆盖）。
    const auto rows=facade.tdTableFor("one");
    QCOMPARE(rows.size(),3);
    QCOMPARE(rows[0].md,0.);QCOMPARE(rows[0].timeMs,-35.);
    QCOMPARE(rows[1].md,110.);QCOMPARE(rows[1].timeMs,50.);
    QCOMPARE(rows[2].md,210.);QCOMPARE(rows[2].timeMs,100.);
    QCOMPARE(rows[0].timeReference,QStringLiteral("MSL"));
    // 建模：时间基准面以上段被裁（不整表拒），域内插值可用、域外 NaN。
    SectionWorkbench workbench(&cat);
    seismic::TimeDepthModel model;double shift=0;QString status,ref;
    QVERIFY(workbench.mdTimeDepth("one",&model,&shift,&status,&ref));
    QCOMPARE(ref,QStringLiteral("MSL"));
    QVERIFY(!std::isfinite(model.DepthToTwtMs(50.)));
    QVERIFY(std::abs(model.DepthToTwtMs(150.)-70.)<1e-9); // 110→50、210→100 线性内插
    // 确认后就绪（曲线+已确认时深双全），stamp 缓存自动失效重查生效；
    // 连井剖面选井面只剩就绪井（one 模型确认后 + two legacy 双全）。
    const auto readinessAfter=paleo::analysisReadiness(&cat,project);
    QVERIFY(readinessAfter.value("one").analysisReady());
    QVERIFY(readinessAfter.value("two").analysisReady());
    QVERIFY(readinessAfter.value("three").tdUsable); // 回落点剔除后可用：与装配、导入期同口径
    QVERIFY(readinessAfter.value("three").hasTimeDepth);
    QVERIFY(!readinessAfter.value("three").analysisReady()); // 无曲线，仍不进分析
    // 装配同一张表：剔除 1 个回落点后建成严格模型，剔除数写进状态；被剔除的点不参与插值
    //（210 m/70 ms 丢掉，80 ms 以上无定义，不外推）。
    seismic::TimeDepthModel dirtyModel;
    QVERIFY(workbench.mdTimeDepth("three",&dirtyModel,&shift,&status,&ref));
    QVERIFY(status.contains(QStringLiteral("1 个时间回落点")));
    QVERIFY(std::abs(dirtyModel.TwtMsToDepth(65.)-130.)<1e-9); // 110→50、150→80 线性内插
    QVERIFY(!std::isfinite(dirtyModel.TwtMsToDepth(90.)));
    WellSectionWorkflow wf(&cat);
    const auto choices=wf.wellChoices();
    QCOMPARE(choices.size(),2);
    QVERIFY(std::any_of(choices.begin(),choices.end(),
                        [](const WellSectionWorkflow::WellChoice &c){return c.id==QStringLiteral("one");}));
    QVERIFY(facade.lastError().isEmpty());
  }

  // ---- 方向 98 ②：store 间距契约（可空列——「缺」与「等距」可区分）----
  void sectionStoreSpacingContract() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString dbPath =
        QDir(dir.path()).filePath(QStringLiteral("sp.project.sqlite"));
    metadata::WellSectionStore store(dbPath);
    QString err;
    QVERIFY2(store.open(&err), qPrintable(err));
    // 域 + 间距 round-trip。
    auto rec = store.save(QStringLiteral("fence-1"),
                          {QStringLiteral("well-1")}, {},
                          wellsection::DepthDomain::TVD,
                          wellsection::SpacingMode::Proportional, &err);
    QVERIFY2(rec.valid(), qPrintable(err));
    QCOMPARE(rec.depthDomain, wellsection::DepthDomain::TVD);
    QVERIFY(rec.spacing.has_value());
    QCOMPARE(*rec.spacing, wellsection::SpacingMode::Proportional);
    const auto loaded = store.load(QStringLiteral("fence-1"), &err);
    QCOMPARE(loaded.depthDomain, wellsection::DepthDomain::TVD);
    QVERIFY(loaded.spacing.has_value());
    QCOMPARE(*loaded.spacing, wellsection::SpacingMode::Proportional);
    // 缺省 spacing 落库 = NULL：读回 nullopt（方向 98 前旧库行同语义——
    // 调用方据此回落当前状态并如实标注，不拿 Equal 冒充存档）。
    rec = store.save(QStringLiteral("fence-2"),
                     {QStringLiteral("well-2")}, {},
                     wellsection::DepthDomain::MD, std::nullopt, &err);
    QVERIFY2(rec.valid(), qPrintable(err));
    QVERIFY(!rec.spacing.has_value());
    QVERIFY(!store.load(QStringLiteral("fence-2"), &err).spacing.has_value());
    // 存等距再改缺档 → 覆盖 + 版本推进 + nullopt 语义恒定。
    rec = store.save(QStringLiteral("fence-2"),
                     {QStringLiteral("well-2")}, {},
                     wellsection::DepthDomain::MD,
                     wellsection::SpacingMode::Equal, &err);
    QCOMPARE(rec.version, 2);
    const auto updated = store.load(QStringLiteral("fence-2"), &err);
    QVERIFY(updated.spacing.has_value());
    QCOMPARE(*updated.spacing, wellsection::SpacingMode::Equal);
    rec = store.save(QStringLiteral("fence-2"),
                     {QStringLiteral("well-2")}, {},
                     wellsection::DepthDomain::MD, std::nullopt, &err);
    QVERIFY(!store.load(QStringLiteral("fence-2"), &err).spacing.has_value());
  }

  // ---- 方向 98 ③：多解释来源仲裁——显式选择 + 默认最新对拍 + 落选可见 ----
  void lithoSourceSelectionArbitration() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog cat;
    QString err;
    QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
    QVERIFY2(buildCatalog(cat, QDir(dir.path()), &err), qPrintable(err));

    // 种子一份解释资产（版本号 + 段深 + 词面 + 模型名可参数化）。
    const auto seedAsset = [&dir](DataCatalog &c, const QString &assetId,
                                  const QString &displayName, int version,
                                  double top, double base,
                                  const QString &litho, const QString &model,
                                  QString *e) {
      const QString path =
          QDir(dir.path()).filePath(assetId + QStringLiteral(".json"));
      if (!writeText(path,
                     QStringLiteral(
                         "{\"schema\":1,"
                         "\"provenance\":{\"source\":\"welllogfacies\","
                         "\"modelName\":\"%1\",\"modelVersion\":\"v%2\"},"
                         "\"intervals\":[{\"wellId\":\"well-1\","
                         "\"top\":%3,\"base\":%4,\"litho\":\"%5\"}]}")
                         .arg(model)
                         .arg(version)
                         .arg(top)
                         .arg(base)
                         .arg(litho)))
        return false;
      CatalogAsset a;
      a.id = assetId;
      a.type = QStringLiteral("well_litho_intervals");
      a.format = QStringLiteral("json");
      a.displayName = displayName;
      if (!c.addAsset(a, e))
        return false;
      CatalogVersion v;
      v.id = QStringLiteral("v-") + assetId;
      v.assetId = a.id;
      v.managed = false;
      v.path = path;
      v.stage = QStringLiteral("DERIVED");
      v.versionNumber = version;
      if (!c.addVersion(v, e))
        return false;
      EntityAssetLink l;
      l.entityType = QStringLiteral("well");
      l.entityId = QStringLiteral("well-1");
      l.assetId = a.id;
      l.role = QStringLiteral("interpretation");
      return c.addLink(l, e);
    };
    // 两份同井解释资产：v1 细砂岩 100-150（模型甲）/ v2 泥岩 200-250
    //（模型乙）——默认仲裁取 v2。
    QVERIFY2(seedAsset(cat, QStringLiteral("li-old"), QStringLiteral("解释1"),
                       1, 100, 150, QStringLiteral("细砂岩"),
                       QStringLiteral("模型甲"), &err),
             qPrintable(err));
    QVERIFY2(seedAsset(cat, QStringLiteral("li-new"), QStringLiteral("解释2"),
                       2, 200, 250, QStringLiteral("泥岩"),
                       QStringLiteral("模型乙"), &err),
             qPrintable(err));

    // 消费一次（无任务服务 → 同步 emit；QCOMPARE 宏内含 return;，不可进
    // 非 void lambda——断言移到调用侧）。
    const auto consume =
        [](WellSectionWorkflow &wf,
           QStringList *warnings) -> QVector<wellsection::LithoSegment> {
          QSignalSpy spy(&wf, &WellSectionWorkflow::sectionReady);
          wf.request({QStringLiteral("well-1")}, {});
          *warnings = spy[0][2].toStringList();
          return spy[0][1].value<QVector<wellsection::Well>>().first().litho;
        };
    // needle 是源码 UTF-8 字面——fromUtf8 解码（QLatin1String 会把多字节
    // 中文按单字节 Latin-1 误读，恒不命中）。
    const auto hasWarning = [](const QStringList &ws, const char *needle) {
      for (const QString &w : ws)
        if (w.contains(QString::fromUtf8(needle)))
          return true;
      return false;
    };

    // 1) 默认仲裁对拍不变：取最新（v2 泥岩 200-250），段值与旧口径一致；
    //    新增可见面：告警点名消费对象 + 落选对象，provenance 点名消费资产。
    {
      WellSectionWorkflow wf(&cat);
      QStringList warnings;
      const auto segs = consume(wf, &warnings);
      QCOMPARE(segs.size(), 1);
      QCOMPARE(segs[0].litho, QStringLiteral("泥岩"));
      QCOMPARE(segs[0].topMd, 200.0);
      QCOMPARE(segs[0].baseMd, 250.0);
      QVERIFY2(hasWarning(warnings, "默认取最新"),
               qPrintable(QStringLiteral("多份候选默认路径要点名消费对象；实得告警：%1")
                              .arg(warnings.join(QStringLiteral(" | ")))));
      QVERIFY2(hasWarning(warnings, "解释1（v1）"),
               "落选资产要进告警（TODOS:75 无提示收口）");
      QCOMPARE(segs[0].provenance,
               QStringLiteral("welllogfacies 模型乙 v2 · 解释2（v2）"));
      // 候选枚举面：版本降序（最新在前），label 与告警/题注同名。
      const auto choices = wf.lithoSourceChoices(QStringLiteral("well-1"));
      QCOMPARE(choices.size(), 2);
      QCOMPARE(choices.first().assetId, QStringLiteral("li-new"));
      QVERIFY(choices.first().label.contains(QStringLiteral("解释2")));
    }

    // 2) 显式选择 v1：消费切到旧资产；告警点名选择与落选；信号发出；
    //    选择失效回落默认 + 告警；清空选择回默认仲裁。
    {
      WellSectionWorkflow wf(&cat);
      QSignalSpy selSpy(&wf, &WellSectionWorkflow::lithoSelectionChanged);
      wf.setLithoAssetSelection(QStringLiteral("well-1"),
                                QStringLiteral("li-old"));
      QCOMPARE(selSpy.size(), 1);
      QCOMPARE(selSpy[0][0].toString(), QStringLiteral("well-1"));
      QCOMPARE(selSpy[0][1].toString(), QStringLiteral("li-old"));
      QStringList warnings;
      const auto segs = consume(wf, &warnings);
      QCOMPARE(segs.size(), 1);
      QCOMPARE(segs[0].litho, QStringLiteral("细砂岩"));
      QCOMPARE(segs[0].topMd, 100.0);
      QVERIFY2(hasWarning(warnings, "显式选择"), "选择路径要可追溯");
      QVERIFY2(hasWarning(warnings, "解释2（v2）"), "落选要点名");
      QVERIFY2(segs[0].provenance.endsWith(QStringLiteral("解释1（v1）")),
               qPrintable(segs[0].provenance));

      wf.setLithoAssetSelection(QStringLiteral("well-1"),
                                QStringLiteral("li-ghost"));
      warnings.clear();
      const auto fallback = consume(wf, &warnings);
      QCOMPARE(fallback.first().litho, QStringLiteral("泥岩"));
      QVERIFY2(hasWarning(warnings, "回落最新版本"), "失效选择要如实告警");

      selSpy.clear();
      wf.setLithoAssetSelection(QStringLiteral("well-1"), QString());
      QCOMPARE(selSpy.size(), 1);
      QCOMPARE(consume(wf, &warnings).first().litho,
               QStringLiteral("泥岩"));
    }

    // 3) 选择持久化 round-trip（store 表）：落库 → 新 workflow 灌入恢复
    //    → 消费与显式选择一致；清空选择（空 assetId）= 删行（幂等）。
    {
      const QString dbPath = QDir(dir.path()).filePath(QStringLiteral(
          "sel.project.sqlite"));
      metadata::WellSectionStore store(dbPath);
      QString storeErr;
      QVERIFY2(store.open(&storeErr), qPrintable(storeErr));
      QVERIFY(store.loadInterpretationSelections(&storeErr).isEmpty());
      QVERIFY2(store.saveInterpretationSelection(
                   QStringLiteral("well-1"), QStringLiteral("li-old"),
                   &storeErr),
               qPrintable(storeErr));
      const auto saved = store.loadInterpretationSelections(&storeErr);
      QCOMPARE(saved.value(QStringLiteral("well-1")),
               QStringLiteral("li-old"));
      WellSectionWorkflow restored(&cat);
      restored.setLithoAssetSelections(saved); // 恢复路径不发信号
      QStringList warnings;
      QCOMPARE(restored.lithoAssetSelections().value(
                   QStringLiteral("well-1")),
               QStringLiteral("li-old"));
      QCOMPARE(consume(restored, &warnings).first().litho,
               QStringLiteral("细砂岩"));
      QVERIFY2(store.saveInterpretationSelection(
                   QStringLiteral("well-1"), QString(), &storeErr),
               qPrintable(storeErr));
      QVERIFY(store.loadInterpretationSelections(&storeErr).isEmpty());
      QVERIFY2(store.saveInterpretationSelection(
                   QStringLiteral("well-1"), QString(), &storeErr),
               qPrintable(storeErr)); // 再删幂等
    }

    // 4) 单份候选零改动（默认行为对拍）：无新增告警、provenance 无后缀
    //    ——与方向 69 口径逐字一致。
    {
      QTemporaryDir d2;
      DataCatalog c2;
      QString e2;
      QVERIFY2(c2.open(d2.path(), &e2), qPrintable(e2));
      QVERIFY2(buildCatalog(c2, QDir(d2.path()), &e2), qPrintable(e2));
      QVERIFY2(seedAsset(c2, QStringLiteral("li-only"),
                         QStringLiteral("唯一解释"), 3, 10, 20,
                         QStringLiteral("细砂岩"), QStringLiteral("模型甲"),
                         &e2),
               qPrintable(e2));
      WellSectionWorkflow wf(&c2);
      QStringList warnings;
      const auto segs = consume(wf, &warnings);
      QCOMPARE(segs.first().litho, QStringLiteral("细砂岩"));
      QCOMPARE(segs.first().provenance,
               QStringLiteral("welllogfacies 模型甲 v3")); // 无 · 后缀
      QVERIFY(!hasWarning(warnings, "默认取最新"));
      QVERIFY(!hasWarning(warnings, "落选"));
    }
  }

  // ---- 方向 98 ④：completed 信号 → 缓存落盘 → publishLithoAsset →
  // catalog 登记 → 剖面消费 全链（TODOS:76-78 缺的端到端缝）----
  void wellFaciesCompletedPublishE2E() {
    // 本机极小 HTTP 服务（models + predict 同步 200 completed）——与
    // tst_wellfacies 同款模式，只留本链需要的最小面。
    class MiniServer {
      public:
        QTcpServer server;
        MiniServer() {
          server.listen(QHostAddress::LocalHost);
          QObject::connect(&server, &QTcpServer::newConnection, &server,
                           [this] {
                             while (server.hasPendingConnections()) {
                               auto *s = server.nextPendingConnection();
                               auto buffer = std::make_shared<QByteArray>();
                               QObject::connect(s, &QTcpSocket::disconnected,
                                                s, &QObject::deleteLater);
                               QObject::connect(
                                   s, &QTcpSocket::readyRead, s,
                                   [this, s, buffer] {
                                     *buffer += s->readAll();
                                     const auto end =
                                         buffer->indexOf("\r\n\r\n");
                                     if (end < 0)
                                       return;
                                     const QByteArray request = *buffer;
                                     buffer->clear();
                                     const auto path =
                                         request.split(' ').value(1);
                                     QJsonObject json;
                                     if (path.endsWith("/models")) {
                                       json = QJsonObject{
                                           {"models",
                                            QJsonArray{QJsonObject{
                                                {"id", "model-1"},
                                                {"name",
                                                 QStringLiteral("测试微相")},
                                                {"version", "v1"},
                                                {"inputSchema",
                                                 QJsonObject{
                                                     {"formationGroup",
                                                      QStringLiteral(
                                                          "恩平组")},
                                                     {"curves",
                                                      QJsonArray{"GR"}},
                                                     {"categoricalFields",
                                                      QJsonArray{
                                                          QStringLiteral(
                                                              "段"),
                                                          QStringLiteral(
                                                              "岩性")}},
                                                     {"labels", QJsonArray{QStringLiteral("河口坝")}},
                                                     {"window", 128}}}}}}};
                                     } else {
                                       // predict：128 行全标「河口坝」→ 一段。
                                       QJsonArray preds;
                                       for (int i = 0; i < 128; ++i)
                                         preds.append(QJsonObject{
                                             {"wellName",
                                              QStringLiteral("A1")},
                                             {"depth", 1000.0 + i * 0.125},
                                             {"label",
                                              QStringLiteral("河口坝")},
                                             {"confidence", 0.9}});
                                       json = QJsonObject{
                                           {"jobId", "job-e2e"},
                                           {"status", "completed"},
                                           {"model",
                                            QJsonObject{
                                                {"name",
                                                 QStringLiteral("测试微相")},
                                                {"version", "v1"}}},
                                           {"predictions", preds}};
                                     }
                                     const QByteArray payload =
                                         QJsonDocument(json)
                                             .toJson(QJsonDocument::Compact);
                                     s->write(
                                         "HTTP/1.1 200 OK\r\nContent-Type: "
                                         "application/json\r\nConnection: "
                                         "close\r\nContent-Length: " +
                                         QByteArray::number(payload.size()) +
                                         "\r\n\r\n" + payload);
                                     s->disconnectFromHost();
                                   });
                             }
                           });
        }
        WellFaciesConfig config() const {
          WellFaciesConfig c;
          c.baseUrl = QUrl(QStringLiteral("http://127.0.0.1:%1/api/v1")
                               .arg(server.serverPort()));
          c.apiKey = "test-key";
          return c;
        }
    };
    MiniServer server;

    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog cat;
    QString err;
    QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
    QVERIFY2(buildCatalog(cat, QDir(dir.path()), &err), qPrintable(err));

    // 井数据：满足模型输入（GR 128 点 + 恩平组/段 + 岩性 + 相），井名 A1
    // 在 catalog 唯一解析到 well-1。
    WellComposite::ComprehensiveWellData data;
    data.wellName = QStringLiteral("A1");
    data.minDepth = 1000;
    data.maxDepth = 1016;
    WellComposite::CurveData gr;
    gr.name = "GR";
    gr.unit = "API";
    for (int i = 0; i < 128; ++i) {
      gr.depths.append(1000 + i * 0.125f);
      gr.values.append(80 + i * 0.1f);
    }
    data.continuousCurves = {gr};
    WellComposite::FormationInterval group;
    group.name = QStringLiteral("恩平组");
    group.unitType = QStringLiteral("组");
    group.topDepth = 1000;
    group.bottomDepth = 1016;
    auto member = group;
    member.name = QStringLiteral("恩平一段");
    member.unitType = QStringLiteral("段");
    data.formationIntervals = {group, member};
    WellComposite::LithologyInterval lith;
    lith.topDepth = 1000;
    lith.bottomDepth = 1016;
    lith.lithoName = QStringLiteral("细砂岩");
    data.lithologyIntervals = {lith};
    WellComposite::FaciesInterval observed;
    observed.topDepth = 1000;
    observed.bottomDepth = 1016;
    observed.microFacies = QStringLiteral("原解释");
    data.faciesIntervals = {observed};

    // 全链驱动：configure（不落盘）→ setData（触发模型拉取）→ run →
    // 服务 completed → workflow 缓存落盘 + publish + 状态行（TODOS:76-78）。
    WellFaciesWorkflow faciesWf;
    QSignalSpy statusSpy(&faciesWf, &WellFaciesWorkflow::statusChanged);
    QSignalSpy readySpy(&faciesWf, &WellFaciesWorkflow::resultReady);
    QSignalSpy availSpy(&faciesWf,
                        &WellFaciesWorkflow::availabilityChanged);
    faciesWf.configure(server.config(), /*persist=*/false);
    faciesWf.setCatalog(&cat);
    faciesWf.setData(data);
    // 输入就绪（模型表到达 + 输入契约满足）——run 的门禁前提。
    QTRY_VERIFY_WITH_TIMEOUT(
        [&] {
          for (const auto &a : availSpy)
            if (a.at(0).toBool() && a.at(1).toString().isEmpty())
              return true;
          return false;
        }(),
        20000);
    faciesWf.run();
    bool done = false;
    QTRY_VERIFY_WITH_TIMEOUT(
        [&] {
          for (const auto &s : statusSpy)
            if (s.at(0).toString().contains(QStringLiteral("预测完成")))
              done = true;
          return done;
        }(),
        20000);
    QVERIFY(done);
    QVERIFY(readySpy.size() >= 1);
    QString finalNote;
    for (const auto &s : statusSpy) {
      const QString msg = s.at(0).toString();
      if (msg.contains(QStringLiteral("预测完成")))
        finalNote = msg;
    }
    QVERIFY2(finalNote.contains(QStringLiteral("结果已保存")),
             qPrintable(finalNote)); // 缓存写入（不是保存失败措辞）
    QVERIFY2(finalNote.contains(QStringLiteral("地质成果已保存")),
             qPrintable(finalNote)); // publishLithoAsset 空返回 + catalog 绑定

    // catalog 登记：DERIVED 资产 + per-well interpretation 链接。
    QVector<CatalogAsset> lithoAssets;
    for (const CatalogAsset &a : cat.assets())
      if (a.type == QLatin1String("well_litho_intervals"))
        lithoAssets << a;
    QCOMPARE(lithoAssets.size(), 1);
    bool linked = false;
    for (const EntityAssetLink &l :
         cat.linksForEntity(QStringLiteral("well-1")))
      linked = linked || (l.assetId == lithoAssets.first().id &&
                          l.role == QLatin1String("interpretation"));
    QVERIFY2(linked, "completed 链必须落 per-well interpretation 链接");

    // 消费面：剖面按井链接吃到预测段（河口坝 1000-1016，带来源标注）。
    WellSectionWorkflow wf(&cat);
    QSignalSpy sectionSpy(&wf, &WellSectionWorkflow::sectionReady);
    wf.request({QStringLiteral("well-1")}, {});
    QCOMPARE(sectionSpy.size(), 1);
    const auto wells = sectionSpy[0][1].value<QVector<wellsection::Well>>();
    QCOMPARE(wells.first().litho.size(), 1);
    QCOMPARE(wells.first().litho.first().litho, QStringLiteral("河口坝"));
    QCOMPARE(wells.first().litho.first().topMd, 1000.0);
    QCOMPARE(wells.first().litho.first().source,
             wellsection::LithoSource::Interpreted);
    QCOMPARE(wells.first().litho.first().provenance,
             QStringLiteral("welllogfacies 测试微相 v1"));
  }

  // 分层来源切换（用户：两套层序可切）——剖面井集 tops 链接并集入候选；
  // 空选择 = 各井主链接（默认）；显式选择只消费该资产，未挂接的井如实
  // 空 tops + 告警；选回空恢复原口径。
  void topsSourceSwitching() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog cat;
    QString err;
    QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
    QVERIFY2(buildCatalog(cat, QDir(dir.path()), &err), qPrintable(err));

    // 再挂一份非主「细分层」tops 资产给 well-1/well-2（不同层名 D61/D62；
    // well-3 不挂——未挂接告警的断言面）。
    const QString finePath = dir.filePath(QStringLiteral("tops_fine.dat"));
    QVERIFY2(writeText(finePath,
                       QStringLiteral(
                           "#WellTops File From SMI\n"
                           "#WellName    Name         MD           X            Y            Z            TVD          Time(ms)\n"
                           "A1           D61          150.000      100.000      0.000        -140.000     140.000      -99999.000\n"
                           "A1           D62          250.000      100.000      0.000        -240.000     240.000      -99999.000\n"
                           "A2           D61          160.000      200.000      0.000        -150.000     150.000      -99999.000\n"
                           "A2           D62          260.000      200.000      0.000        -250.000     250.000      -99999.000\n")),
             qPrintable(err));
    CatalogAsset a;
    a.id = QStringLiteral("ast-tops-fine");
    a.type = QStringLiteral("well_stratification");
    a.displayName = QStringLiteral("细分层.dat");
    QVERIFY2(cat.addAsset(a, &err), qPrintable(err));
    CatalogVersion v;
    v.id = QStringLiteral("v-tops-fine");
    v.assetId = a.id;
    v.managed = false;
    v.path = finePath;
    v.stage = QStringLiteral("RAW");
    v.versionNumber = 1;
    QVERIFY2(cat.addVersion(v, &err), qPrintable(err));
    for (const QString &wid : {QStringLiteral("well-1"), QStringLiteral("well-2")})
    {
      EntityAssetLink l;
      l.entityId = wid;
      l.entityType = QStringLiteral("well");
      l.role = QStringLiteral("tops");
      l.assetId = a.id;
      l.isPrimary = false; // 非主：主链接仍是 buildCatalog 的 ast-tops-*
      QVERIFY2(cat.addLink(l, &err), qPrintable(err));
    }

    WellSectionWorkflow wf(&cat);
    // 候选 = 剖面井集 tops 链接并集：well-1/well-2 各自主 tops +
    // 共享细分层 = 3 份；名字带 displayName。
    const auto choices =
        wf.topsSourceChoices({QStringLiteral("well-1"), QStringLiteral("well-2")});
    QCOMPARE(choices.size(), 3);
    QVERIFY([&] {
      for (const auto &c : choices)
        if (c.assetId == QLatin1String("ast-tops-fine"))
          return c.label.contains(QStringLiteral("细分层.dat"));
      return false;
    }());

    const auto topsNames = [](WellSectionWorkflow &w,
                              const QString &wellId,
                              QStringList *warnings) -> QStringList {
      QSignalSpy spy(&w, &WellSectionWorkflow::sectionReady);
      w.request({wellId}, {});
      const auto wells = spy.at(0).at(1).value<QVector<wellsection::Well>>();
      QStringList names;
      for (const auto &t : wells.first().tops)
        names << t.name;
      *warnings = spy.at(0).at(2).toStringList();
      return names;
    };

    // 默认：主分层（A/B；C 缺 MD 被剔）。
    QStringList warnings;
    QStringList names = topsNames(wf, QStringLiteral("well-1"), &warnings);
    QVERIFY(names.contains(QStringLiteral("A")));
    QVERIFY(names.contains(QStringLiteral("B")));
    QVERIFY(!names.contains(QStringLiteral("D61")));

    // 切到细分层：D61/D62，主层名不再出现。
    wf.setTopsSource(QStringLiteral("ast-tops-fine"));
    names = topsNames(wf, QStringLiteral("well-1"), &warnings);
    QCOMPARE(names, QStringList({QStringLiteral("D61"), QStringLiteral("D62")}));

    // 未挂接所选资产的井：空 tops + 点名告警（不伪造别的来源）。
    names = topsNames(wf, QStringLiteral("well-3"), &warnings);
    QVERIFY(names.isEmpty());
    QVERIFY([&] {
      for (const QString &w : warnings)
        if (w.contains(QStringLiteral("未挂接所选分层来源")))
          return true;
      return false;
    }());

    // 选回默认恢复主分层。
    wf.setTopsSource(QString());
    names = topsNames(wf, QStringLiteral("well-1"), &warnings);
    QVERIFY(names.contains(QStringLiteral("A")));
  }

  // opt-02（W4）：时深表装载失败不再静默——无效表（时间非单调）与
  // TVD-only 表（连井剖面 MD 域契约用不上）都如实入警告；好表井对照
  // 不告警且时深就位。井间地震缝的「缺少时深关系」从此有因可查。
  void timeDepthLoadFailuresWarn() {
    QTemporaryDir tmp;
    QDir dir(tmp.path());
    QString err;
    DataCatalog cat;
    QVERIFY(cat.open(dir.path()));
    QVERIFY(addEntity(cat, QStringLiteral("well-1"), QStringLiteral("A1"),
                      true, 100, 0, 350));
    QVERIFY(addEntity(cat, QStringLiteral("well-2"), QStringLiteral("A2"),
                      true, 200, 0, 350));
    QVERIFY(addEntity(cat, QStringLiteral("well-3"), QStringLiteral("A3"),
                      true, 300, 0, 350));
    const QString badTd = dir.filePath(QStringLiteral("bad_td.dat"));
    QVERIFY(writeText(badTd, QStringLiteral(
                                 "#TIME TVDSS TVD MD\n"
                                 "100 0 1000 1000\n"
                                 "90 0 2000 2000\n"))); // 时间回落 → 严格表拒收
    QVERIFY(addFileLink(cat, QStringLiteral("well-1"),
                        QStringLiteral("time_depth"),
                        QStringLiteral("ast-td-bad"), badTd,
                        QStringLiteral("time_depth"), &err));
    const QString tvdOnlyTd = dir.filePath(QStringLiteral("tvdonly_td.dat"));
    QVERIFY(writeText(tvdOnlyTd, QStringLiteral("#TIME TVDSS TVD\n"
                                                "100 0 1000\n"
                                                "200 0 2000\n")));
    QVERIFY(addFileLink(cat, QStringLiteral("well-2"),
                        QStringLiteral("time_depth"),
                        QStringLiteral("ast-td-tvdonly"), tvdOnlyTd,
                        QStringLiteral("time_depth"), &err));
    const QString goodTd = dir.filePath(QStringLiteral("good_td.dat"));
    QVERIFY(writeText(goodTd, QStringLiteral("#TIME TVDSS TVD MD\n"
                                             "100 0 1000 1000\n"
                                             "200 0 2000 2000\n")));
    QVERIFY(addFileLink(cat, QStringLiteral("well-3"),
                        QStringLiteral("time_depth"),
                        QStringLiteral("ast-td-good"), goodTd,
                        QStringLiteral("time_depth"), &err));
    WellSectionWorkflow wf(&cat);
    QSignalSpy spy(&wf, &WellSectionWorkflow::sectionReady);
    wf.request({QStringLiteral("well-1"), QStringLiteral("well-2"),
                QStringLiteral("well-3")},
               {QStringLiteral("GR")});
    QCOMPARE(spy.size(), 1); // 无任务服务 → 同步发射
    const auto wells = spy[0][1].value<QVector<wellsection::Well>>();
    QCOMPARE(wells.size(), 3);
    const QStringList warnings = spy[0][2].toStringList();
    const QString blob = warnings.join(QLatin1Char('\n'));
    // 坏表：点名 + 原因（旧实现零告警，先红）。
    QVERIFY(blob.contains(QStringLiteral("A1")));
    QVERIFY(blob.contains(QStringLiteral("时深表无效")));
    // TVD-only 表：点名 + MD 域口径说明（旧实现零告警，先红）。
    QVERIFY(blob.contains(QStringLiteral("A2")));
    QVERIFY(blob.contains(QStringLiteral("TVD 列")));
    // 好表井：无告警 + 时深就位（对照组不受新告警路径影响）。
    QVERIFY(!blob.contains(QStringLiteral("A3")));
    QVERIFY(wells[2].timeDepth.has_value());
    QVERIFY(!wells[0].timeDepth.has_value());
    QVERIFY(!wells[1].timeDepth.has_value());
  }

  // 混排时深表（采样曲线里夹着时间更早的实测点，HZ21-1-1/HZ19-3-2 型）：连井剖面与
  // 导入期建框架共用同一套归一化——回落点剔除后照常装配，剔除数如实入警告。此前
  // 一处回落即整表拒收，而导入期早已用同一张表建出地震层位道，两边结论相反。
  void mixedTimeDepthTableIsNormalizedWithWarning() {
    QTemporaryDir tmp;
    QDir dir(tmp.path());
    QString err;
    DataCatalog cat;
    QVERIFY(cat.open(dir.path()));
    QVERIFY(addEntity(cat, QStringLiteral("well-1"), QStringLiteral("A1"),
                      true, 100, 0, 350));
    const QString mixedTd = dir.filePath(QStringLiteral("mixed_td.dat"));
    QVERIFY(writeText(mixedTd, QStringLiteral(
                          "#TIME TVDSS TVD MD\n"
                          "100 0 1000 1000\n"
                          "200 0 2000 2000\n"
                          "150 0 2500 2500\n" // 时间回落：实测点夹在采样曲线里
                          "300 0 3000 3000\n")));
    QVERIFY(addFileLink(cat, QStringLiteral("well-1"),
                        QStringLiteral("time_depth"),
                        QStringLiteral("ast-td-mixed"), mixedTd,
                        QStringLiteral("time_depth"), &err));
    WellSectionWorkflow wf(&cat);
    QSignalSpy spy(&wf, &WellSectionWorkflow::sectionReady);
    wf.request({QStringLiteral("well-1")}, {QStringLiteral("GR")});
    QCOMPARE(spy.size(), 1);
    const auto wells = spy[0][1].value<QVector<wellsection::Well>>();
    QCOMPARE(wells.size(), 1);
    QVERIFY(wells[0].timeDepth.has_value());
    // 回落点不参与插值：2000→200、3000→300 之间线性，250 ms → 2500 m。
    QVERIFY(std::abs(wells[0].timeDepth->model.TwtMsToDepth(250.) - 2500.) < 1e-9);
    const QStringList warnings = spy[0][2].toStringList();
    const QString blob = warnings.join(QLatin1Char('\n'));
    QVERIFY(blob.contains(QStringLiteral("A1")));
    QVERIFY(blob.contains(QStringLiteral("1 个时间回落点")));
    QVERIFY(!blob.contains(QStringLiteral("时深表无效")));
  }

  // 连井剖面「按空间关系重排」+ 画线吸附井集（wellRoute 同坐标口径）。
  void workbenchSpatialOrderAndSnapWells() {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    DataCatalog cat;
    QString err;
    QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
    // W1(0,0) W2(10,0) W3(20,0) W4(5,0)；N5 无坐标
    QVERIFY(addEntity(cat, QStringLiteral("W1"), QStringLiteral("A1"), true,
                      0.0, 0.0, 1000));
    QVERIFY(addEntity(cat, QStringLiteral("W2"), QStringLiteral("A2"), true,
                      10.0, 0.0, 1000));
    QVERIFY(addEntity(cat, QStringLiteral("W3"), QStringLiteral("A3"), true,
                      20.0, 0.0, 1000));
    QVERIFY(addEntity(cat, QStringLiteral("W4"), QStringLiteral("A4"), true,
                      5.0, 0.0, 1000));
    QVERIFY(addEntity(cat, QStringLiteral("N5"), QStringLiteral("A5"), false,
                      0.0, 0.0, 1000));
    SectionWorkbench wb(&cat);
    const QStringList in{QStringLiteral("W1"), QStringLiteral("W2"),
                         QStringLiteral("W3"), QStringLiteral("W4")};
    QCOMPARE(wb.spatiallyOrderedWells(in, QStringLiteral("nearest")),
             QStringList({QStringLiteral("W1"), QStringLiteral("W4"),
                          QStringLiteral("W2"), QStringLiteral("W3")}));
    // 共线井主轴 = x 向：pca 序与最近邻序一致
    QCOMPARE(wb.spatiallyOrderedWells(in, QStringLiteral("pca")),
             QStringList({QStringLiteral("W1"), QStringLiteral("W4"),
                          QStringLiteral("W2"), QStringLiteral("W3")}));
    // 未知 mode → 原序
    QCOMPARE(wb.spatiallyOrderedWells(in, QStringLiteral("bogus")), in);
    // 吸附井集：只含有效坐标井，id/name/x/y 就位
    const auto snap = wb.wellSnapWells();
    QCOMPARE(snap.size(), 4);
    QCOMPARE(snap.first().id, QStringLiteral("W1"));
    QCOMPARE(snap.first().name, QStringLiteral("A1"));
    QCOMPARE(snap.first().x, 0.0);
    QCOMPARE(snap.first().y, 0.0);
    for (const auto &w : snap)
      QVERIFY(w.hasCoordinates());
  }
};

QTEST_GUILESS_MAIN(TestWellSectionWorkflow)
#include "tst_wellsection_workflow.moc"
