// 层：视图
// src/ui/docking/ — ADS 旧版布局 XML 清洗（file-budget 拆分自 dockhost.cpp）：
// 把已退役/重复的 Widget 名映射或剔除，同步丢弃空 Area 并重写父 Splitter 的
// Count/Sizes；全部 Area 被剔除时返回空字节，让 restoreLayout 走 fallback。
#include <QByteArray>
#include <QHash>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <utility>

namespace paleo::docking::detail {
namespace {

QString mapLegacyDockName(const QString &name, const QSet<QString> &knownIds) {
  if (knownIds.contains(name)) return name;
  static const QHash<QString, QString> kLegacyAliases = {
      {QStringLiteral("seismic3d"), QStringLiteral("seismic3dDock")},
      {QStringLiteral("seismic3dPanel"), QStringLiteral("seismic3dDock")},
      {QStringLiteral("mapBook"), QStringLiteral("mapBookDock")},
      {QStringLiteral("mapBookPanel"), QStringLiteral("mapBookDock")},
      {QStringLiteral("faciesMapping"), QStringLiteral("faciesMappingDock")},
      {QStringLiteral("faciesMappingPanel"), QStringLiteral("faciesMappingDock")},
      {QStringLiteral("propertyModel"), QStringLiteral("propertyModelDock")},
      {QStringLiteral("propertyModelPanel"), QStringLiteral("propertyModelDock")},
  };
  const QString bare = name.startsWith(QLatin1String("view.")) ? name.mid(5) : name;
  const auto it = kLegacyAliases.constFind(bare);
  const QString target = it != kLegacyAliases.cend() ? it.value() : bare;
  for (const auto &prefix : {QStringLiteral("view."), QStringLiteral("panel.")}) {
    if (knownIds.contains(prefix + target)) return prefix + target;
  }
  return knownIds.contains(target) ? target : QString();
}

struct Ctx {
  const QSet<QString> &known;
  QSet<QString> emitted;
  bool modified = false, sawArea = false;
  explicit Ctx(const QSet<QString> &ids) : known(ids) {}
};

struct Node {
  bool splitter = false;
  int origIndex = 0;
  QXmlStreamAttributes attrs;
  QVector<QXmlStreamAttributes> widgets;
  QList<Node> children;
  QList<int> sizes;
};

Node readArea(QXmlStreamReader &reader, Ctx &ctx) {
  Node node;
  node.attrs = reader.attributes();
  for (int depth = 1; !reader.atEnd() && depth > 0;) {
    const auto inner = reader.readNext();
    if (reader.hasError()) return {};
    if (inner == QXmlStreamReader::StartElement) {
      if (++depth == 2 && reader.name() == QLatin1String("Widget")) {
        const QXmlStreamAttributes w = reader.attributes();
        const QString orig = w.value(QLatin1String("Name")).toString();
        const QString mapped = mapLegacyDockName(orig, ctx.known);
        if (mapped.isEmpty() || ctx.emitted.contains(mapped)) ctx.modified = true;
        else {
          ctx.emitted.insert(mapped);
          QXmlStreamAttributes nw;
          for (const auto &a : w) {
            if (a.name() == QLatin1String("Name")) {
              if (mapped != orig) ctx.modified = true;
              nw.append(QStringLiteral("Name"), mapped);
            } else nw.append(a);
          }
          node.widgets.append(std::move(nw));
        }
      }
    } else if (inner == QXmlStreamReader::EndElement) --depth;
  }
  if (node.widgets.isEmpty()) { ctx.modified = true; return node; }
  ctx.sawArea = true;
  int curIdx = node.attrs.value(QLatin1String("CurrentIndex")).toInt();
  if (curIdx < 0 || curIdx >= node.widgets.size()) curIdx = 0;
  QString current = node.attrs.value(QLatin1String("Current")).toString();
  if (!current.isEmpty()) {
    const QString mapped = mapLegacyDockName(current, ctx.known);
    bool kept = false;
    for (const auto &w : node.widgets) kept = kept || w.value(QLatin1String("Name")) == mapped;
    if (!kept || mapped != current) {
      current = kept ? mapped : node.widgets.first().value(QLatin1String("Name")).toString();
      ctx.modified = true;
    }
  }
  QXmlStreamAttributes attrs;
  for (const auto &a : node.attrs) {
    if (a.name() == QLatin1String("Tabs")) attrs.append(QStringLiteral("Tabs"), QString::number(node.widgets.size()));
    else if (a.name() == QLatin1String("CurrentIndex")) attrs.append(QStringLiteral("CurrentIndex"), QString::number(curIdx));
    else if (a.name() == QLatin1String("Current")) attrs.append(QStringLiteral("Current"), current);
    else attrs.append(a);
  }
  node.attrs = attrs;
  return node;
}

Node readSplitter(QXmlStreamReader &reader, Ctx &ctx) {
  Node node;
  node.splitter = true;
  node.attrs = reader.attributes();
  int childIndex = 0;
  while (!reader.atEnd()) {
    const auto tok = reader.readNext();
    if (reader.hasError()) return {};
    if (tok == QXmlStreamReader::EndElement) break;
    if (tok != QXmlStreamReader::StartElement) continue;
    if (reader.name() == QLatin1String("Area") || reader.name() == QLatin1String("Splitter")) {
      Node child = reader.name() == QLatin1String("Area") ? readArea(reader, ctx) : readSplitter(reader, ctx);
      child.origIndex = childIndex++;
      node.children.append(std::move(child));
    } else if (reader.name() == QLatin1String("Sizes")) {
      const QStringList parts = reader.readElementText().split(QLatin1Char(' '), Qt::SkipEmptyParts);
      for (const QString &p : parts) { bool ok = false; const int v = p.toInt(&ok); if (ok) node.sizes.append(v); }
    } else reader.skipCurrentElement();
  }
  return node;
}

bool pruneNode(Node &node, Ctx &ctx) {
  if (!node.splitter) return !node.widgets.isEmpty();
  QList<Node> kept;
  QList<int> sizes;
  for (Node &child : node.children) {
    if (!pruneNode(child, ctx)) { ctx.modified = true; continue; }
    const int idx = child.origIndex;
    sizes.append(idx >= 0 && idx < node.sizes.size() ? node.sizes.at(idx) : 100);
    kept.append(std::move(child));
  }
  if (kept.isEmpty()) return false;
  if (kept.size() != node.children.size() || sizes != node.sizes) ctx.modified = true;
  node.children = std::move(kept);
  node.sizes = sizes;
  QXmlStreamAttributes attrs;
  for (const auto &a : node.attrs) {
    if (a.name() == QLatin1String("Count")) attrs.append(QStringLiteral("Count"), QString::number(node.children.size()));
    else attrs.append(a);
  }
  node.attrs = attrs;
  return true;
}

void writeNode(QXmlStreamWriter &writer, const Node &node) {
  if (!node.splitter) {
    writer.writeStartElement(QStringLiteral("Area"));
    writer.writeAttributes(node.attrs);
    for (const auto &w : node.widgets) { writer.writeEmptyElement(QStringLiteral("Widget")); writer.writeAttributes(w); }
    writer.writeEndElement();
    return;
  }
  writer.writeStartElement(QStringLiteral("Splitter"));
  writer.writeAttributes(node.attrs);
  for (const Node &child : node.children) writeNode(writer, child);
  writer.writeStartElement(QStringLiteral("Sizes"));
  QString sizes;
  for (int s : node.sizes) sizes += QString::number(s) + QLatin1Char(' ');
  writer.writeCharacters(sizes);
  writer.writeEndElement();
  writer.writeEndElement();
}

} // namespace

QByteArray sanitizeLegacyAdsLayout(const QByteArray &state, const QSet<QString> &knownIds) {
  // ADS 默认以 qCompress 压缩保存布局（非 "<?xml" 开头）；先解压再清洗，改写后按原格式压回。
  const bool compressed = !state.startsWith("<?xml");
  const QByteArray xml = compressed ? qUncompress(state) : state;
  if (xml.isEmpty() || !xml.contains("QtAdvancedDockingSystem")) return state;
  QXmlStreamReader reader(xml);
  QByteArray out;
  QXmlStreamWriter writer(&out);
  Ctx ctx(knownIds);
  bool sawRoot = false;
  while (!reader.atEnd()) {
    const auto token = reader.readNext();
    if (reader.hasError()) return state;
    if (token == QXmlStreamReader::StartDocument) { writer.writeStartDocument(); continue; }
    if (token == QXmlStreamReader::EndDocument) { writer.writeEndDocument(); continue; }
    if (token == QXmlStreamReader::StartElement) {
      const QString elemName = reader.name().toString();
      if (elemName == QLatin1String("QtAdvancedDockingSystem")) sawRoot = true;
      if (elemName == QLatin1String("Area") || elemName == QLatin1String("Splitter")) {
        Node node = elemName == QLatin1String("Area") ? readArea(reader, ctx) : readSplitter(reader, ctx);
        if (reader.hasError()) return state;
        if (pruneNode(node, ctx)) writeNode(writer, node);
        continue;
      }
      writer.writeStartElement(elemName);
      writer.writeAttributes(reader.attributes());
    } else if (token == QXmlStreamReader::EndElement) {
      writer.writeEndElement();
    } else if (token == QXmlStreamReader::Characters) {
      writer.writeCharacters(reader.text().toString());
    }
  }
  if (!sawRoot || !ctx.sawArea) return {};
  if (!ctx.modified) return state;
  return compressed ? qCompress(out, 9) : out;
}

} // namespace paleo::docking::detail
