// 层：数据
// io 角色：解析
#include "dlisparser.h"
#include "parserissues_internal.h"

#include "../domain/wellnumeric.h"
#include "lasparser.h" // LasParser::fileSizeLimit（大文件防护共用口径）
#include "recordchecksum.h"
#include <QCoreApplication> // #561：错误/issue 文案走 translate（io 层口径同 segyreader）
#include <QFile>
#include <QFileInfo>

#include <cmath>
#include <cstring>
#include <limits>

// RP66 v1 字节布局（全大端；dlisparser.h 头注释 + ledger 逐条对账）：
//   SUL 80B：[0..3] 序号 [4..8] "V1.00" [9..14] "RECORD" [15..19] VR 上限
//            [20..79] 存储单元标识。
//   VR：[len u16][0xFF][0x01]，len 含 4B 头；一个 VR 装整数个 LRS——可来自
//        多个 LR，一个 LR 也可跨多个 VR 分段（前驱/后继位 0x40/0x20）。
//   LRS：[len u16][attrs u8][type u8][body][trailer]，len 含头尾；attrs 位
//        0x80=EFLR 0x40=前驱 0x20=后继 0x10=加密 0x08=加密包
//        0x04=校验和 0x02=尾长 0x01=填充；trailer 自尾部剥：
//        [pad: padcount 1B + pad 字节][traillen 2B][checksum 2B]。
//   组件描述符：role=高 3 位（SET 0xE0 / RSET 0xC0 / RDSET 0xA0 / 保留 0x80 /
//        OBJECT 0x60 / INVATR 0x40 / ATTRIB 0x20 / ABSATR 0x00）；
//        SET 位 0x10=type 0x08=name；OBJECT 位 0x10=name；
//        ATTRIB 位 0x10=label 0x08=count 0x04=repc 0x02=units 0x01=value，
//        特征按位序出现（label→count→repc→units→value）。
//   FDATA 体：[OBNAME 帧引用][UVARI 帧号][slots...]，每 slot 一个通道样本
//        （元素数 = DIMENSION 积，元素宽 = 表示码宽）。
#include "dlisparser_internal.h"

using namespace paleo::dlis_detail;

bool DlisParser::sniff(const QString &path)
{
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly))
    return false;
  return sniff(f);
}
bool DlisParser::sniff(QIODevice &f)
{
  const QByteArray head = f.read(200);
  if (head.size() < 80)
    return false;
  const uchar *p = reinterpret_cast<const uchar *>(head.constData());
  for (int o = 0; o + 80 <= head.size(); ++o)
  {
    const bool rev = p[o + 4] == 'V' && p[o + 5] >= '0' && p[o + 5] <= '9' &&
                     p[o + 6] == '.' && p[o + 7] >= '0' && p[o + 7] <= '9' &&
                     p[o + 8] >= '0' && p[o + 8] <= '9';
    const bool rec = p[o + 9] == 'R' && p[o + 10] == 'E' && p[o + 11] == 'C' &&
                     p[o + 12] == 'O' && p[o + 13] == 'R' && p[o + 14] == 'D';
    if (rev && rec)
      return true;
  }
  return false;
}

bool DlisParser::parse(const QString &path, LasHeaderInfo &header,
                       QList<LasCurve> &curves, QString *error,
                       QList<LasIssue> *issues)
{
  if (error)
    error->clear();
  header = LasHeaderInfo{};
  curves.clear();

  QFile f(path);
  if (!f.open(QIODevice::ReadOnly))
  {
    if (error)
      *error = QCoreApplication::translate("DlisParser", "无法打开 %1").arg(path);
    return false;
  }

  // 与 LasParser::parseDoc 同口径的大文件防护（头扫描不受文件大小闸，但
  // 后继链累积预算同款——walk 内 #467 闸）
  if (QFileInfo(path).size() > LasParser::fileSizeLimit())
  {
    if (issues)
    {
      LasIssue issue;
      issue.severity = LasIssue::Severity::Error;
      issue.category = LasIssue::Category::Oversize;
      issue.message = QCoreApplication::translate("DlisParser", "文件 %1 超过整读上限（%2 MB）——井曲线体拒绝整读")
                           .arg(QFileInfo(path).fileName())
                           .arg(LasParser::fileSizeLimit() / (1024 * 1024));
      issues->append(issue);
    }
    if (error)
      *error = QCoreApplication::translate("DlisParser", "文件超过整读上限（Oversize）");
    return false;
  }

  Walker w;
  const auto wr = walk(f, w, /*stopAtFirstFdata=*/false, issues);
  if (!wr)
  {
    if (error)
      *error = wr.message();
    return false;
  }
  const DlisWalkResult r = wr.value();
  if (r == DlisWalkResult::StoppedAtNextFile)
  {
    // 多逻辑文件：已解部分保留（诚实面），调用方按 issues 知晓边界
  }

  header.wellName = w.wellName;
  header.sawAscii = w.sawAnyFdata;
  header.nullValue = paleo::wellnumeric::kLasDefaultNull; // DLIS 无全局 NULL：缺失值本身是 NaN/省略帧
  header.indexBasis = indexBasisFor(w);
  const QStringList names = catalogNames(w);
  header.curveNames = names;
  if (names.isEmpty())
  {
    if (error)
      *error = w.sawAnyFdata
                   ? QCoreApplication::translate("DlisParser", "无可用曲线（主帧通道全部为白名单子结构）")
                   : QCoreApplication::translate("DlisParser", "无帧数据（FDATA）——井曲线读面需要至少一帧");
    return false;
  }

  const FrameState fr = w.frames.value(w.firstDataFrameKey);
  for (const DlisParser::Obname &chRef : fr.channels)
  {
    const ChannelState ch = w.channels.value(obnameKey(chRef));
    qint64 elems = 1;
    if (!dimProduct(ch.dimension, &elems))
      continue;
    // 白名单通道：目录里没有的（catalogNames 同口径）——含 UVARI/ORIGIN
    // 标量（consumeFdata 已解码其值，这里必须收，否则静默丢弃）。
    if (elems != 1 || !whitelistedScalarNumeric(ch.repc))
      continue;
    LasCurve curve;
    curve.name = chRef.id;
    curve.unit = ch.units;
    curve.descr = ch.descr.isEmpty() ? w.longNames.value(ch.longNameRef)
                                     : ch.descr;
    curve.values = w.values.value(obnameKey(chRef));
    curves.append(curve);
  }
  // 行对齐：以索引道为准（缺帧通道补 NaN，不截断别道——半帧诚实面）
  const int rows = curves.isEmpty() ? 0 : curves.first().values.size();
  for (LasCurve &c : curves)
  {
    if (c.values.size() != rows)
    {
      addIssue(issues, LasIssue::Severity::Warning, LasIssue::Category::Format,
               QCoreApplication::translate("DlisParser", "通道 %1 行数 %2 与索引道 %3 不齐——补 NaN")
                   .arg(c.name)
                   .arg(c.values.size())
                   .arg(rows));
      c.values.resize(rows, std::numeric_limits<double>::quiet_NaN());
    }
  }
  return true;
}

bool DlisParser::parseHeader(const QString &path, LasHeaderInfo &out,
                             QString *error, QList<LasIssue> *issues)
{
  if (error)
    error->clear();
  out = LasHeaderInfo{};

  QFile f(path);
  if (!f.open(QIODevice::ReadOnly))
  {
    if (error)
      *error = QCoreApplication::translate("DlisParser", "无法打开 %1").arg(path);
    return false;
  }

  return parseHeader(f, out, error, issues);
}
bool DlisParser::parseHeader(QIODevice &f, LasHeaderInfo &out,
                             QString *error, QList<LasIssue> *issues)
{
  out = {}; if (error) error->clear();
  Walker w;
  const auto wr = walk(f, w, /*stopAtFirstFdata=*/true, issues);
  if (!wr)
  {
    if (error)
      *error = wr.message();
    return false;
  }

  out.wellName = w.wellName;
  out.sawAscii = w.sawAnyFdata;
  out.nullValue = paleo::wellnumeric::kLasDefaultNull;
  out.indexBasis = indexBasisFor(w);
  out.curveNames = catalogNames(w);
  if (out.curveNames.isEmpty())
  {
    if (error)
      *error = QCoreApplication::translate("DlisParser", "头扫描未取得曲线目录（无 CHANNEL/FRAME 或全部为"
                              "白名单子结构）");
    return false;
  }
  return true;
}

