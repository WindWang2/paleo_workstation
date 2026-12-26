// 层：视图
#include "trackregistry.h"

#include <QCoreApplication>
#include <QMap>
#include <QVariantMap>

namespace WellComposite
{

// ----------------------------------------------------------------------------
// TrackSpec 序列化
// ----------------------------------------------------------------------------
QVariantMap TrackSpec::toVariantMap() const
{
  QVariantMap m;
  m.insert(QStringLiteral("type"), typeId);
  m.insert(QStringLiteral("title"), title);
  m.insert(QStringLiteral("width"), width);
  m.insert(QStringLiteral("visible"), visible);
  m.insert(QStringLiteral("print"), printIncluded);
  m.insert(QStringLiteral("params"), params);
  return m;
}

TrackSpec TrackSpec::fromVariantMap(const QVariantMap &map)
{
  TrackSpec spec;
  spec.typeId = map.value(QStringLiteral("type")).toString();
  spec.title = map.value(QStringLiteral("title")).toString();
  spec.width = map.value(QStringLiteral("width"), 100.0).toReal();
  spec.visible = map.value(QStringLiteral("visible"), true).toBool();
  spec.printIncluded = map.value(QStringLiteral("print"), true).toBool();
  spec.params = map.value(QStringLiteral("params")).toMap();
  return spec;
}

// ----------------------------------------------------------------------------
// 曲线覆盖应用（D1.7 各曲线独立量程/单位/色 + D3.12 覆盖层）
// ----------------------------------------------------------------------------
CurveData applyCurveOverride(const CurveData &src, const QVariantMap &overrideMap)
{
  CurveData c = src;
  if (overrideMap.isEmpty())
    return c;
  if (overrideMap.contains(QStringLiteral("min")))
    c.minScale = overrideMap.value(QStringLiteral("min")).toFloat();
  if (overrideMap.contains(QStringLiteral("max")))
    c.maxScale = overrideMap.value(QStringLiteral("max")).toFloat();
  if (overrideMap.contains(QStringLiteral("log")))
    c.isLogarithmic = overrideMap.value(QStringLiteral("log")).toBool();
  if (overrideMap.contains(QStringLiteral("unit")))
    c.unit = overrideMap.value(QStringLiteral("unit")).toString();
  if (overrideMap.contains(QStringLiteral("color")))
    c.color = QColor(overrideMap.value(QStringLiteral("color")).toString());
  if (overrideMap.contains(QStringLiteral("penWidth")))
    c.penWidth = overrideMap.value(QStringLiteral("penWidth")).toFloat();
  return c;
}

// ----------------------------------------------------------------------------
// TrackRegistry
// ----------------------------------------------------------------------------
QString TrackRegistry::typeIdForEnum(TrackType type)
{
  switch (type)
  {
  case TrackType::DepthScale: return QStringLiteral("depth");
  case TrackType::Text: return QStringLiteral("text");
  case TrackType::Formation: return QStringLiteral("formation");
  case TrackType::Lithology: return QStringLiteral("litho");
  case TrackType::Core: return QStringLiteral("core");
  case TrackType::Image: return QStringLiteral("image");
  case TrackType::Curve: return QStringLiteral("curve");
  case TrackType::Symbol: return QStringLiteral("symbol");
  case TrackType::StratigraphyCompound: return QStringLiteral("strat");
  case TrackType::FaciesCompound: return QStringLiteral("facies");
  }
  return QString();
}

TrackType TrackRegistry::enumForTypeId(const QString &typeId)
{
  static const QMap<QString, TrackType> map = {
      {QStringLiteral("depth"), TrackType::DepthScale},
      {QStringLiteral("text"), TrackType::Text},
      {QStringLiteral("formation"), TrackType::Formation},
      {QStringLiteral("litho"), TrackType::Lithology},
      {QStringLiteral("core"), TrackType::Core},
      {QStringLiteral("image"), TrackType::Image},
      {QStringLiteral("curve"), TrackType::Curve},
      {QStringLiteral("symbol"), TrackType::Symbol},
      {QStringLiteral("strat"), TrackType::StratigraphyCompound},
      {QStringLiteral("facies"), TrackType::FaciesCompound},
      // curve 道的语义变体（D1.2 词表：Curve/Litho/Facies/Strat/Discrete/Text/Depth/GR）
      {QStringLiteral("gr"), TrackType::Curve},
      {QStringLiteral("discrete"), TrackType::Curve},
  };
  return map.value(typeId, TrackType::Curve);
}

TrackRegistry &TrackRegistry::instance()
{
  static TrackRegistry inst;
  return inst;
}

TrackRegistry::TrackRegistry()
{
  ensureBuiltins();
}

void TrackRegistry::registerType(const TrackRegistryEntry &entry)
{
  m_entries.insert(entry.typeId, entry);
}

bool TrackRegistry::contains(const QString &typeId) const
{
  return m_entries.contains(typeId);
}

const TrackRegistryEntry *TrackRegistry::entry(const QString &typeId) const
{
  const auto it = m_entries.constFind(typeId);
  return it == m_entries.constEnd() ? nullptr : &it.value();
}

QStringList TrackRegistry::typeIds() const
{
  return m_entries.keys();
}

QStringList TrackRegistry::userCreatableTypeIds() const
{
  QStringList ids;
  for (const auto &e : m_entries)
    if (e.userCreatable)
      ids << e.typeId;
  return ids;
}

QString TrackRegistry::displayName(const QString &typeId) const
{
  const auto *e = entry(typeId);
  if (!e)
    return typeId;
  const QByteArray source = e->displayName.toUtf8();
  return QCoreApplication::translate("WellComposite::TrackRegistry", source.constData());
}

std::shared_ptr<WellTrack> TrackRegistry::createTrack(const TrackSpec &spec) const
{
  const auto *e = entry(spec.typeId);
  if (!e || !e->create)
    return nullptr;
  auto track = e->create(spec);
  if (!track)
    return nullptr;
  track->setTitle(spec.title);
  track->setWidth(spec.width);
  track->setVisible(spec.visible);
  track->setPrintIncluded(spec.printIncluded);
  return track;
}

TrackSpec TrackRegistry::captureSpec(const std::shared_ptr<WellTrack> &track) const
{
  TrackSpec spec;
  if (!track)
    return spec;
  spec.typeId = typeIdForEnum(track->type());
  const auto *e = entry(spec.typeId);
  if (e && e->capture)
    spec = e->capture(track); // 捕获器只填类型参数
  spec.typeId = typeIdForEnum(track->type()); // typeId 统一由此处钉死
  spec.title = track->title();
  spec.width = track->width();
  spec.visible = track->isVisible();
  spec.printIncluded = track->isPrintIncluded();
  return spec;
}

// ----------------------------------------------------------------------------
// 内置类型注册（D1.2 词表全覆盖：Curve/Litho/Facies/Strat/Discrete/Text/Depth/GR
// + 既有 Core/Image/Symbol/Formation）
// ----------------------------------------------------------------------------
void TrackRegistry::ensureBuiltins()
{
  if (!m_entries.isEmpty())
    return;

  // 公共捕获器：标题/宽度/可见性由 captureSpec 统一回填，这里只捕获类型参数
  const auto noParams = [](const std::shared_ptr<WellTrack> &) { return TrackSpec(); };

  registerType({QStringLiteral("depth"), QStringLiteral(QT_TRANSLATE_NOOP("WellComposite::TrackRegistry", "深度标尺道")), 64.0, false,
                [](const TrackSpec &spec) -> std::shared_ptr<WellTrack> {
                  auto t = std::make_shared<DepthScaleTrack>(spec.width);
                  const QString ratio = spec.params.value(QStringLiteral("scaleRatio")).toString();
                  if (!ratio.isEmpty())
                    t->setScaleRatio(ratio);
                  return t;
                },
                [](const std::shared_ptr<WellTrack> &t) -> TrackSpec {
                  TrackSpec spec;
                  spec.typeId = QStringLiteral("depth");
                  if (auto dst = std::dynamic_pointer_cast<DepthScaleTrack>(t))
                    spec.params.insert(QStringLiteral("scaleRatio"), dst->scaleRatio());
                  return spec;
                }});

  registerType({QStringLiteral("text"), QStringLiteral(QT_TRANSLATE_NOOP("WellComposite::TrackRegistry", "文本道")), 110.0, true,
                [](const TrackSpec &) -> std::shared_ptr<WellTrack> {
                  return std::make_shared<TextTrack>();
                },
                noParams});

  registerType({QStringLiteral("formation"), QStringLiteral(QT_TRANSLATE_NOOP("WellComposite::TrackRegistry", "地层分层道")), 80.0, true,
                [](const TrackSpec &spec) -> std::shared_ptr<WellTrack> {
                  auto t = std::make_shared<FormationTrack>();
                  // D-01：数据源身份随 spec 持久化/恢复（标题可被用户改名）。
                  const QString source = spec.params.value(QStringLiteral("formationSource")).toString();
                  if (source == QLatin1String("sequence"))
                    t->setSource(FormationTrack::FormationSource::Sequence);
                  else if (source == QLatin1String("sand"))
                    t->setSource(FormationTrack::FormationSource::SandGroup);
                  return t;
                },
                [](const std::shared_ptr<WellTrack> &track) {
                  TrackSpec spec;
                  if (auto ft = std::dynamic_pointer_cast<FormationTrack>(track))
                    switch (ft->source())
                    {
                      case FormationTrack::FormationSource::Sequence:
                        spec.params.insert(QStringLiteral("formationSource"), QStringLiteral("sequence"));
                        break;
                      case FormationTrack::FormationSource::SandGroup:
                        spec.params.insert(QStringLiteral("formationSource"), QStringLiteral("sand"));
                        break;
                      case FormationTrack::FormationSource::Layers:
                        break; // 缺省即分层，不写（旧会话文件兼容）
                    }
                  return spec;
                }});

  registerType({QStringLiteral("litho"), QStringLiteral(QT_TRANSLATE_NOOP("WellComposite::TrackRegistry", "岩性道")), 80.0, true,
                [](const TrackSpec &spec) -> std::shared_ptr<WellTrack> {
                  auto t = std::make_shared<LithologyTrack>();
                  t->setGrainQuantum(spec.params.value(QStringLiteral("grainQuantum"), 1.0).toDouble());
                  t->setWidthEncoding(spec.params.value(QStringLiteral("widthEncoding"), true).toBool());
                  return t;
                },
                [](const std::shared_ptr<WellTrack> &track) {
                  TrackSpec spec;
                  if (auto lt = std::dynamic_pointer_cast<LithologyTrack>(track))
                  {
                    spec.params.insert(QStringLiteral("grainQuantum"), lt->grainQuantum());
                    spec.params.insert(QStringLiteral("widthEncoding"), lt->widthEncoding());
                  }
                  return spec;
                }});

  registerType({QStringLiteral("core"), QStringLiteral(QT_TRANSLATE_NOOP("WellComposite::TrackRegistry", "取芯道")), 65.0, true,
                [](const TrackSpec &) -> std::shared_ptr<WellTrack> {
                  return std::make_shared<CoreTrack>();
                },
                noParams});

  registerType({QStringLiteral("image"), QStringLiteral(QT_TRANSLATE_NOOP("WellComposite::TrackRegistry", "图片道")), 110.0, true,
                [](const TrackSpec &) -> std::shared_ptr<WellTrack> {
                  return std::make_shared<ImageTrack>();
                },
                noParams});

  registerType({QStringLiteral("symbol"), QStringLiteral(QT_TRANSLATE_NOOP("WellComposite::TrackRegistry", "符号道")), 48.0, true,
                [](const TrackSpec &) -> std::shared_ptr<WellTrack> {
                  return std::make_shared<SymbolTrack>();
                },
                noParams});

  registerType({QStringLiteral("strat"), QStringLiteral(QT_TRANSLATE_NOOP("WellComposite::TrackRegistry", "地层组合道 (系|统|组)")), 145.0, true,
                [](const TrackSpec &) -> std::shared_ptr<WellTrack> {
                  return std::make_shared<StratigraphyCompoundTrack>();
                },
                noParams});

  registerType({QStringLiteral("facies"), QStringLiteral(QT_TRANSLATE_NOOP("WellComposite::TrackRegistry", "沉积相组合道 (相|亚|微)")), 180.0, true,
                [](const TrackSpec &) -> std::shared_ptr<WellTrack> {
                  return std::make_shared<FaciesCompoundTrack>();
                },
                noParams});

  // 曲线道族（curve = 通用组合 / gr = 单 GR 预设 / discrete = 离散散点）：
  // 道内曲线集在 spec.params.curves（曲线名列表），数据体由装配方（面板）按名注入。
  const auto makeCurveTrack = [](const TrackSpec &spec, CurveDisplayMode mode) -> std::shared_ptr<WellTrack> {
    auto t = std::make_shared<CurveTrack>(spec.title, spec.width);
    t->setShowGrid(spec.showGrid());
    t->setGridDensity(spec.gridDensity());
    // curves 数据注入走 WellCompositePanel::applySpec 之后（工厂只建空壳，
    // 数据体由 TrackAssembly 在有 ComprehensiveWellData 上下文时回填——见 trackops）
    Q_UNUSED(mode);
    return t;
  };
  // 捕获曲线道内各曲线的有效显示参数（D3.12 覆盖层，键契约见 TrackSpec::
  // curveOverrides）：min/max/log/unit/color 五键全量捕获（不是差量）——captureSpec
  // 拿不到曲线池，无从判断「与池值相同」，落成绝对有效值后由
  // injectCurvesFromData 覆写到池值上，往返等价。
  const auto curveOverridesOf = [](const CurveTrack &ct) {
    QVariantMap ov;
    for (const auto &c : ct.curves())
    {
      QVariantMap one;
      one.insert(QStringLiteral("min"), c.minScale);
      one.insert(QStringLiteral("max"), c.maxScale);
      one.insert(QStringLiteral("log"), c.isLogarithmic);
      one.insert(QStringLiteral("unit"), c.unit);
      one.insert(QStringLiteral("color"), c.color.name());
      ov.insert(c.name, one);
    }
    return ov;
  };
  registerType({QStringLiteral("curve"), QStringLiteral(QT_TRANSLATE_NOOP("WellComposite::TrackRegistry", "测井曲线道")), 170.0, true,
                [makeCurveTrack](const TrackSpec &spec) { return makeCurveTrack(spec, CurveDisplayMode::Continuous); },
                [curveOverridesOf](const std::shared_ptr<WellTrack> &t) -> TrackSpec {
                  TrackSpec spec;
                  spec.typeId = QStringLiteral("curve");
                  if (auto ct = std::dynamic_pointer_cast<CurveTrack>(t))
                  {
                    QStringList names;
                    for (const auto &c : ct->curves())
                      names << c.name;
                    spec.params.insert(QStringLiteral("curves"), names);
                    spec.params.insert(QStringLiteral("showGrid"), ct->showGrid());
                    spec.params.insert(QStringLiteral("gridDensity"), ct->gridDensity());
                    // D3.12：道内各曲线的有效量程/单位/颜色/对数态一并捕获
                    // （curveOverrides 契约键）。此前只捕曲线名，对话框往返或
                    // 会话恢复即把覆盖层静默清空。
                    spec.setCurveOverrides(curveOverridesOf(*ct));
                  }
                  return spec;
                }});
  registerType({QStringLiteral("gr"), QStringLiteral(QT_TRANSLATE_NOOP("WellComposite::TrackRegistry", "GR 岩性曲线道")), 120.0, true,
                [makeCurveTrack](const TrackSpec &spec) { return makeCurveTrack(spec, CurveDisplayMode::Continuous); },
                [curveOverridesOf](const std::shared_ptr<WellTrack> &t) -> TrackSpec {
                  TrackSpec spec;
                  spec.typeId = QStringLiteral("gr");
                  if (auto ct = std::dynamic_pointer_cast<CurveTrack>(t))
                  {
                    QStringList names;
                    for (const auto &c : ct->curves())
                      names << c.name;
                    spec.params.insert(QStringLiteral("curves"), names);
                    spec.setCurveOverrides(curveOverridesOf(*ct));
                  }
                  return spec;
                }});
  registerType({QStringLiteral("discrete"), QStringLiteral(QT_TRANSLATE_NOOP("WellComposite::TrackRegistry", "离散实测散点道")), 160.0, true,
                [makeCurveTrack](const TrackSpec &spec) { return makeCurveTrack(spec, CurveDisplayMode::Discrete); },
                [curveOverridesOf](const std::shared_ptr<WellTrack> &t) -> TrackSpec {
                  TrackSpec spec;
                  spec.typeId = QStringLiteral("discrete");
                  if (auto ct = std::dynamic_pointer_cast<CurveTrack>(t))
                  {
                    QStringList names;
                    for (const auto &c : ct->curves())
                      names << c.name;
                    spec.params.insert(QStringLiteral("curves"), names);
                    spec.setCurveOverrides(curveOverridesOf(*ct));
                  }
                  return spec;
                }});
}

} // namespace WellComposite
