// 层：数据
// io 角色：解析
#pragma once

// PR-2.4：dlisparser.cpp（1595 行）拆 TU 的跨 TU 共享声明。
// 原匿名 namespace 的 RP66 表示码、字节游标、EFLR 结构、Walker 等移入
// paleo::dlis_detail（自由函数改为 inline）；EFLR 解析 parseEflr 与走查主循环
// walk 的定义移到 dlisparser_eflr.cpp / dlisparser_walk.cpp。函数体逐字搬迁。

#include "dlisparser.h"
#include "../domain/result.h"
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

namespace paleo::dlis_detail
{
using paleo::io_detail::addIssue;
  // 表示码（RP66 v1 磁盘编号）
  enum RepCode
  {
    RepFshort = 1, RepFsingl = 2, RepFsing1 = 3, RepFsing2 = 4,
    RepIsingl = 5, RepVsingl = 6, RepFdoubl = 7, RepFdoub1 = 8,
    RepFdoub2 = 9, RepCsingl = 10, RepCdoubl = 11, RepSshort = 12,
    RepSnorm = 13, RepSlong = 14, RepUshort = 15, RepUnorm = 16,
    RepUlong = 17, RepUvari = 18, RepIdent = 19, RepAscii = 20,
    RepDtime = 21, RepOrigin = 22, RepObname = 23, RepObjref = 24,
    RepAttref = 25, RepStatus = 26, RepUnits = 27,
  };

  inline   int fixedRepSize(int repc)
  {
    switch (repc)
    {
      case RepFshort: return 2;
      case RepFsingl: case RepIsingl: case RepVsingl: return 4;
      case RepFsing1: return 8;
      case RepFsing2: return 12;
      case RepFdoubl: return 8;
      case RepFdoub1: return 16;
      case RepFdoub2: return 24;
      case RepCsingl: return 8;
      case RepCdoubl: return 16;
      case RepSshort: case RepUshort: case RepStatus: return 1;
      case RepSnorm: case RepUnorm: return 2;
      case RepSlong: case RepUlong: return 4;
      case RepDtime: return 8;
      default: return -1; // 变长（18/19/20/22/23/24/25/27）或未定义（66）
    }
  }

  inline   bool numericRep(int repc)
  {
    switch (repc)
    {
      case RepFshort: case RepFsingl: case RepFsing1: case RepFsing2:
      case RepIsingl: case RepVsingl: case RepFdoubl: case RepFdoub1:
      case RepFdoub2: case RepSshort: case RepSnorm: case RepSlong:
      case RepUshort: case RepUnorm: case RepUlong: case RepUvari:
      case RepOrigin: case RepStatus:
        return true;
      default:
        return false;
    }
  }

  // L-23 半截修复的收口：UVARI/ORIGIN 是可变宽数值表示码（readNumeric 本可
  // 解码），consumeFdata 已按「elems==1 && numericRep && (fixed>0 ||
  // varWidthNumeric)」把它们解进 values——目录（catalogNames）与曲线构造
  // 若仍要求 fixed>0，这些通道被双重排除、数据静默丢弃。三处共用同一
  // 白名单口径。
  inline   bool whitelistedScalarNumeric(int repc)
  {
    return numericRep(repc) &&
           (fixedRepSize(repc) > 0 || repc == RepUvari || repc == RepOrigin);
  }

  // ---- 字节游标：越界置 bad，调用方统一收口报错（不抛异常） ----
  struct DlisCur
  {
    const uchar *p = nullptr;
    const uchar *end = nullptr;
    bool bad = false;

    int left() const { return int(end - p); }
    bool need(int n) const { return left() >= n; }
    void fail() { bad = true; }

    uchar u8()
    {
      if (!need(1)) { bad = true; return 0; }
      return *p++;
    }
    quint16 u16()
    {
      if (!need(2)) { bad = true; return 0; }
      const quint16 v = quint16(p[0]) << 8 | quint16(p[1]);
      p += 2;
      return v;
    }
    quint32 u32()
    {
      if (!need(4)) { bad = true; return 0; }
      const quint32 v = quint32(p[0]) << 24 | quint32(p[1]) << 16 |
                        quint32(p[2]) << 8 | quint32(p[3]);
      p += 4;
      return v;
    }
    qint64 uvari()
    {
      const uchar b = u8();
      if (bad)
        return 0;
      switch (b & 0xC0)
      {
        case 0x00: return qint64(b & 0x3F);
        case 0x40: return (qint64(b & 0x3F) << 8) | u8();
        case 0x80:
        {
          // 逐字节取局部变量再拼接：位或运算的两个操作数无求值顺序保证，
          // 编译器换序即高低字交换（深度/曲线值静默错）。
          const quint32 b1 = u8(), b2 = u8(), b3 = u8();
          return (qint64(b & 0x3F) << 24) | (qint64(b1) << 16) |
                 (qint64(b2) << 8) | qint64(b3);
        }
        default: bad = true; return 0;
      }
    }
    QString ident()
    {
      const uchar n = u8();
      if (bad)
        return QString();
      if (n == 0)
        return QString(); // RP66：0 长度 = 空标识，合法
      if (!need(n)) { bad = true; return QString(); }
      const QString s = QString::fromLatin1(reinterpret_cast<const char *>(p), int(n));
      p += n;
      return s;
    }
    // RP66 ASCII（表示码 20）：长度是 UVARI（IDENT/UNITS 才是 1 字节长度）。
    // 长度 <64 时 UVARI 恰为 1 字节，与 ident 编码重合；≥64 必须按 UVARI 解码。
    QString asciiString()
    {
      const qint64 n = uvari();
      if (bad)
        return QString();
      if (n == 0)
        return QString();
      constexpr qint64 kMaxAsciiBytes = 1LL << 20; // 损坏长度字段上限：1 MiB
      if (n < 0 || n > kMaxAsciiBytes || !need(int(n))) { bad = true; return QString(); }
      const QString s = QString::fromLatin1(reinterpret_cast<const char *>(p), int(n));
      p += n;
      return s;
    }
    DlisParser::Obname obname()
    {
      DlisParser::Obname o;
      o.origin = uvari();
      o.copy = u8();
      o.id = ident();
      return o;
    }
    void skip(int n)
    {
      if (!need(n)) { bad = true; return; }
      p += n;
    }
  };

  inline double bitsToFloat(quint32 bits)
  {
    float f;
    std::memcpy(&f, &bits, sizeof(f));
    return double(f);
  }
  inline double bitsToDouble(quint64 bits)
  {
    double d;
    std::memcpy(&d, &bits, sizeof(d));
    return d;
  }

  // FSHORT（RP66 低精度浮点）：sign 1 / exp 4（无偏置）/ frac 12，
  // 负数 frac 取 2 补码——按规范实现（与 dlisio 参考实现一致）。
  inline double decodeFshort(quint16 v)
  {
    const bool sign = v & 0x8000;
    const int exp = int(v & 0x000F);
    quint16 frac = (v & 0xFFF0) >> 4;
    if (sign)
      frac = quint16(((~frac) & 0x0FFF) + 1);
    const double fraction = double(frac) / double(0x0800);
    return (sign ? -1.0 : 1.0) * fraction * std::pow(2.0, double(exp));
  }

  // ISINGL（IBM 单精度）：sign 1 / exp 7 偏置 64 / 底 16 尾数 24。
  // IEEE 换算走查表算法（Schryer 1983，RP66 附录 B 引用）。
  inline double decodeIbm(quint32 v)
  {
    static const quint32 ieeemax = 0x7FFFFFFF;
    static const quint32 iemaxib = 0x611FFFFF;
    static const quint32 ieminib = 0x21200000;
    static const quint32 it[8] = { 0x21800000, 0x21400000, 0x21000000, 0x21000000,
                                   0x20C00000, 0x20C00000, 0x20C00000, 0x20C00000 };
    static const quint32 mt[8] = { 8, 4, 2, 2, 1, 1, 1, 1 };
    quint32 manthi = v & 0x00FFFFFF;
    const quint32 ix = manthi >> 21;
    const quint32 iexp = ((v & 0x7F000000) - it[ix]) << 1;
    manthi = manthi * mt[ix] + iexp;
    const quint32 inabs = v & 0x7FFFFFFF;
    if (inabs > iemaxib)
      manthi = ieeemax;
    manthi |= (v & 0x80000000);
    const quint32 bits = (inabs < ieminib) ? quint32(0) : manthi;
    return bitsToFloat(bits);
  }

  // VSINGL（VAX F）：字序交换的类 IEEE——sign 1 / exp 8 偏置 128 /
  // 隐藏位尾数 23；磁盘字节 [m0 m1 e0 e1] 组装为 v = x1<<24|x0<<16|x3<<8|x2。
  inline double decodeVax(const uchar *xs)
  {
    const quint32 v = quint32(xs[1]) << 24 | quint32(xs[0]) << 16 |
                      quint32(xs[3]) << 8 | quint32(xs[2]);
    const bool sign = v & 0x80000000;
    const quint32 frac = v & 0x007FFFFF;
    const quint32 exp = (v & 0x7F800000) >> 23;
    if (exp == 0)
      return sign ? std::numeric_limits<double>::quiet_NaN() : 0.0;
    const double significand = double(frac | 0x00800000) / std::pow(2.0, 24);
    return (sign ? -1.0 : 1.0) * significand * std::pow(2.0, double(exp) - 128.0);
  }

  // 读一个数值元素（调用方保证 repc 数值类且字节够）。校验对（FSING1/2、
  // FDOUB1/2）只取 V 值，校验位按 RP66 是写入方断言，读侧不拦截。
  inline double readNumeric(DlisCur &c, int repc)
  {
    switch (repc)
    {
      case RepFshort: return decodeFshort(c.u16());
      case RepFsingl: return bitsToFloat(c.u32());
      case RepFsing1: { const double v = bitsToFloat(c.u32()); c.skip(4); return v; }
      case RepFsing2: { const double v = bitsToFloat(c.u32()); c.skip(8); return v; }
      case RepIsingl: return decodeIbm(c.u32());
      case RepVsingl:
      {
        if (!c.need(4)) { c.fail(); return 0.0; }
        const double v = decodeVax(c.p);
        c.p += 4;
        return v;
      }
      case RepFdoubl:
      {
        // 高低字按序取局部变量：位或的两个 u32() 无求值顺序保证，换序即
        // 高低字交换（Fdoubl/Fdoub1/Fdoub2 同款）。
        const quint32 hi = c.u32();
        const quint32 lo = c.u32();
        return bitsToDouble((quint64(hi) << 32) | lo);
      }
      case RepFdoub1: case RepFdoub2:
      {
        const quint32 hi = c.u32();
        const quint32 lo = c.u32();
        const double v = bitsToDouble((quint64(hi) << 32) | lo);
        c.skip(repc == RepFdoub1 ? 8 : 16);
        return v;
      }
      case RepSshort: return qint8(c.u8());
      case RepSnorm: return qint16(c.u16());
      case RepSlong: return qint32(c.u32());
      case RepUshort: return c.u8();
      case RepUnorm: return c.u16();
      case RepUlong: return c.u32();
      case RepUvari: return double(c.uvari());
      case RepOrigin: return double(c.uvari());
      case RepStatus: return c.u8();
      default: c.fail(); return 0.0;
    }
  }

  // ---- EFLR 中间表示 ----
  struct ElValue
  {
    enum Kind { Empty, Num, Str, Ob, ObList, NumList, Opaque } kind = Empty;
    double num = 0;
    QString str;
    DlisParser::Obname ob;
    QVector<DlisParser::Obname> obList;
    QVector<double> numList;
  };

  struct ElAttr
  {
    QString label;
    qint64 count = 1;   // 显式或模板默认；0 = 无值
    int repc = RepIdent; // RP66 全局默认 IDENT
    QString units;
    bool invariant = false;
    bool absent = false; // ABSATR：连默认语义都没有
    ElValue value;
  };

  struct ElObject
  {
    DlisParser::Obname name;
    QVector<ElAttr> attrs; // 与模板同序
  };

  struct ElSet
  {
    QString type;
    DlisParser::Obname name;
    bool redundant = false;
    QVector<ElAttr> tmpl;
    QVector<ElObject> objects;
  };

  inline   QString obnameKey(const DlisParser::Obname &o)
  {
    return QStringLiteral("%1#%2#%3").arg(o.origin).arg(o.copy).arg(o.id);
  }


  // ---- 流式文件源：QFile 顺序读 + 滚动缓冲 ----
  class ByteSource
  {
  public:
    explicit ByteSource(QIODevice &f) : m_f(f) {}

    // 保证缓冲从 ptr() 起至少 n 字节（或到 EOF 全部给出）
    bool ensure(int n)
    {
      if (m_off + n <= m_buf.size())
        return true;
      if (m_off > 0)
      {
        m_buf.remove(0, m_off);
        m_base += m_off;
        m_off = 0;
      }
      while (m_buf.size() < n)
      {
        const int oldSize = m_buf.size();
        m_buf.resize(oldSize + qMax(65536, n - oldSize));
        const qint64 got = m_f.read(m_buf.data() + oldSize,
                                    m_buf.size() - oldSize);
        if (got <= 0)
        {
          m_buf.resize(oldSize);
          return m_buf.size() >= n; // EOF 或读错误：有多少算多少
        }
        m_buf.resize(oldSize + int(got));
      }
      return true;
    }
    const uchar *ptr() const
    {
      return reinterpret_cast<const uchar *>(m_buf.constData()) + m_off;
    }
    void advance(int n) { m_off += n; }
    int buffered() const { return m_buf.size() - m_off; }
    qint64 offset() const { return m_base + m_off; }
    bool atEnd()
    {
      if (buffered() > 0)
        return false;
      return !ensure(1);
    }

  private:
    QIODevice &m_f;
    QByteArray m_buf;
    qint64 m_base = 0;
    int m_off = 0;
  };

  struct ChannelState
  {
    DlisParser::Obname name;
    QString units;
    int repc = -1;
    QVector<qint64> dimension;
    QString longNameRef;
    QString descr;
    bool unusableNoted = false;
  };

  // #384：DIMENSION 单维上限——浮点码/NaN 的构造 EFLR 走 qint64(double)
  // 是 UB；负值在 dimension 里作「非法」哨兵（维度语义本非负）。
  constexpr double kMaxDim = 1e6;
  inline   qint64 dimFromDouble(double d)
  {
    if (!std::isfinite(d) || d < 0.0 || d > kMaxDim)
      return -1;
    return qint64(d);
  }
  // 乘积带溢出/哨兵检查：false = 维度非法或乘积溢出（调用方拒绝该帧）。
  inline   bool dimProduct(const QVector<qint64> &dim, qint64 *out)
  {
    qint64 elems = 1;
    for (qint64 d : dim)
    {
      if (d < 0 || (d > 0 && elems > std::numeric_limits<qint64>::max() / d))
        return false;
      elems *= d;
    }
    *out = elems;
    return true;
  }

  struct FrameState
  {
    DlisParser::Obname name;
    QVector<DlisParser::Obname> channels;
    QString indexType;
    QString direction;
    bool encrypted = false;
  };

  enum class DlisWalkResult { Ok, StoppedAtNextFile, Error };

  // 单遍走查器：EFLR 状态机 + FDATA 解码（解码模式 = withData）
  struct Walker
  {
    QHash<QString, ChannelState> channels;   // key = obnameKey
    QHash<QString, FrameState> frames;
    QHash<QString, QString> longNames;       // obnameKey → 描述文本
    QString wellName;
    bool sawFirstFhlr = false;
    bool sawAnyFdata = false;
    bool catalogFrozen = false;              // 首帧后目录冻结（多遍文件二次改写不进目录）
    QString firstDataFrameKey;               // 主帧（首个有 FDATA 的帧类型）
    QHash<QString, QVector<double>> values;  // obnameKey → 列值（含索引道）
    QHash<QString, qint64> lastFrameNo;
    QList<QPair<QString, qint64>> frameOrderIssues;
    bool noFormatNoted = false;
    bool multiLfNoted = false;

    void noteFrameNumber(const QString &key, qint64 no, QList<LasIssue> *issues)
    {
      const qint64 prev = lastFrameNo.value(key, 0);
      if (no <= prev && prev > 0)
        addIssue(issues, LasIssue::Severity::Warning, LasIssue::Category::Format,
                 QCoreApplication::translate("DlisParser", "帧类型 %1 帧号 %2 未递增（前值 %3）——按文件序采值")
                     .arg(key.section(QLatin1Char('#'), -1))
                     .arg(no)
                     .arg(prev));
      lastFrameNo.insert(key, no);
    }

    void consumeEflr(int lrType, const ElSet &set, QList<LasIssue> *issues)
    {
      Q_UNUSED(lrType);
      if (set.redundant)
        return; // RP66：冗余集是前文副本，语义消费跳过（结构已验）
      if (set.type == QLatin1String("FILE-HEADER"))
        return; // 首个 FHLR 由调用方记（多逻辑文件边界）
      if (set.type == QLatin1String("ORIGIN"))
      {
        if (!wellName.isEmpty())
          return;
        for (const ElObject &o : set.objects)
          for (const ElAttr &v : o.attrs)
            if (!v.absent && v.label == QLatin1String("WELL-NAME") &&
                v.value.kind == ElValue::Str && !v.value.str.trimmed().isEmpty())
            {
              wellName = v.value.str.trimmed();
              return;
            }
        return;
      }
      if (set.type == QLatin1String("LONG-NAME"))
      {
        for (const ElObject &o : set.objects)
        {
          for (const ElAttr &v : o.attrs)
          {
            if (!v.absent && v.value.kind == ElValue::Str &&
                !v.value.str.trimmed().isEmpty())
            {
              longNames.insert(obnameKey(o.name), v.value.str.trimmed());
              break;
            }
          }
        }
        return;
      }
      if (set.type == QLatin1String("CHANNEL") || set.type == QLatin1String("FRAME"))
      {
        // 主帧确定后目录/解码布局冻结：数据流中后到的定义改写（二次下井
        // 回写头）沿用冻结布局，如实记 issue——否则目录与值会静默错位。
        if (catalogFrozen)
        {
          addIssue(issues, LasIssue::Severity::Warning, LasIssue::Category::Format,
                   QCoreApplication::translate("DlisParser", "首个 FDATA 后又遇 %1 集——目录与解码布局已冻结，"
                                  "改写不生效").arg(set.type));
          return;
        }
      }
      if (set.type == QLatin1String("CHANNEL"))
      {
        for (const ElObject &o : set.objects)
        {
          ChannelState ch;
          ch.name = o.name;
          for (const ElAttr &v : o.attrs)
          {
            if (v.absent)
              continue;
            if (v.label == QLatin1String("REPRESENTATION-CODE") &&
                v.value.kind == ElValue::Num)
              ch.repc = int(v.value.num);
            else if (v.label == QLatin1String("UNITS") &&
                     v.value.kind == ElValue::Str)
              ch.units = v.value.str.trimmed();
            else if (v.label == QLatin1String("DIMENSION"))
            {
              ch.dimension.clear();
              if (v.value.kind == ElValue::NumList)
                for (double d : v.value.numList)
                  ch.dimension.append(dimFromDouble(d));
              else if (v.value.kind == ElValue::Num)
                ch.dimension.append(dimFromDouble(v.value.num));
            }
            else if (v.label == QLatin1String("LONG-NAME") &&
                     v.value.kind == ElValue::ObList && !v.value.obList.isEmpty())
              ch.longNameRef = obnameKey(v.value.obList.first());
          }
          channels.insert(obnameKey(o.name), ch);
        }
        return;
      }
      if (set.type == QLatin1String("FRAME"))
      {
        for (const ElObject &o : set.objects)
        {
          FrameState fr;
          fr.name = o.name;
          for (const ElAttr &v : o.attrs)
          {
            if (v.absent)
              continue;
            if (v.label == QLatin1String("CHANNELS") &&
                v.value.kind == ElValue::ObList)
              fr.channels = v.value.obList;
            else if (v.label == QLatin1String("INDEX-TYPE") &&
                     v.value.kind == ElValue::Str)
              fr.indexType = v.value.str.trimmed();
            else if (v.label == QLatin1String("DIRECTION") &&
                     v.value.kind == ElValue::Str)
              fr.direction = v.value.str.trimmed();
            else if (v.label == QLatin1String("ENCRYPTED") &&
                     v.value.kind == ElValue::Num)
              fr.encrypted = (v.value.num != 0.0);
          }
          frames.insert(obnameKey(o.name), fr);
        }
        return;
      }
      // 其余 Set（AXIS/CALIBRATION/PARAMETER/TOOL/…）：结构已通用解析，
      // 语义不消费——井曲线读面只取上述五类（ledger 白名单外默认可解析）。
    }

    // FDATA 体解码。返回 false = 结构坏（截断/布局不合法）。
    paleo::VoidResult consumeFdata(const uchar *data, int size, QList<LasIssue> *issues)
    {
      DlisCur c{ data, data + size, false };
      const DlisParser::Obname ref = c.obname();
      if (c.bad)
      {
        return paleo::VoidResult::error(QStringLiteral("dlis.fdata_error"), QCoreApplication::translate("DlisParser", "FDATA 帧引用截断"));
      }
      const qint64 frameNo = c.uvari();
      if (c.bad)
      {
        return paleo::VoidResult::error(QStringLiteral("dlis.fdata_error"), QCoreApplication::translate("DlisParser", "FDATA 帧号截断"));
      }
      const QString key = obnameKey(ref);
      if (!frames.contains(key))
      {
        // 帧未定义（RP66 要求引用对象先于 IFLR）——如实报错，不猜
        return paleo::VoidResult::error(QStringLiteral("dlis.fdata_error"), QCoreApplication::translate("DlisParser", "FDATA 引用未定义帧 %1").arg(ref.id));
      }
      const FrameState fr = frames.value(key);
      if (fr.encrypted)
      {
        addIssue(issues, LasIssue::Severity::Warning, LasIssue::Category::Format,
                 QCoreApplication::translate("DlisParser", "帧类型 %1 已加密——跳过（白名单：加密记录）")
                     .arg(ref.id));
        return paleo::VoidResult::ok({});
      }
      if (firstDataFrameKey.isEmpty())
      {
        firstDataFrameKey = key;
        catalogFrozen = true; // 主帧确定：目录冻结（其余帧类型走白名单）
        if (fr.direction == QLatin1String("DECREASING"))
          addIssue(issues, LasIssue::Severity::Info, LasIssue::Category::Format,
                   QCoreApplication::translate("DlisParser", "帧类型 %1 深度递减——按文件序保留")
                     .arg(ref.id));
      }
      noteFrameNumber(key, frameNo, issues);
      if (key != firstDataFrameKey)
      {
        // 白名单：非主帧类型的帧数据不解码（单深度轴表格口径）
        return paleo::VoidResult::ok({});
      }
      for (const DlisParser::Obname &chRef : fr.channels)
      {
        const QString ck = obnameKey(chRef);
        const ChannelState ch = channels.value(ck);
        if (!channels.contains(ck))
        {
          return paleo::VoidResult::error(QStringLiteral("dlis.fdata_error"), QCoreApplication::translate("DlisParser", "帧 %1 引用未定义通道 %2")
                         .arg(ref.id, chRef.id));
        }
        qint64 elems = 1;
        // #384：哨兵/溢出都拒绝本帧——否则槽位宽按回绕值或 0 推进，后续
        // 通道全部从错误偏移读数（静默错值）。
        if (!dimProduct(ch.dimension, &elems))
        {
          return paleo::VoidResult::error(QStringLiteral("dlis.fdata_error"), QCoreApplication::translate("DlisParser", "通道 %1 DIMENSION 非法或元素积溢出")
                         .arg(chRef.id));
        }
        const int fixed = fixedRepSize(ch.repc);
        // L-23：UVARI/ORIGIN 是可变宽数值表示码（readNumeric 本可解码）——
        // 此前 usable 要求 fixed>0，主帧一含 UVARI/ORIGIN 标量通道即整文件
        // 失败，违反「白名单外默认必须解析」的自定契约。
        const bool varWidthNumeric =
            ch.repc == RepUvari || ch.repc == RepOrigin;
        const bool usable =
            elems == 1 && numericRep(ch.repc) && (fixed > 0 || varWidthNumeric);
        if (!usable)
        {
          if (!ch.unusableNoted)
          {
            channels[ck].unusableNoted = true;
            addIssue(issues, LasIssue::Severity::Warning, LasIssue::Category::Format,
                     QCoreApplication::translate("DlisParser", "通道 %1 非标量（元素数 %2，表示码 %3）——"
                                    "白名单：多维/非数值通道不进表，槽位按宽度跳过")
                         .arg(chRef.id)
                         .arg(elems)
                         .arg(ch.repc));
          }
          // 槽位仍按宽度推进（多维 × 元素宽），保证后续通道不错位。
          // 可变宽数值码（UVARI/ORIGIN）多维时按逐元素 uvari() 走位。
          if (varWidthNumeric)
          {
            for (qint64 e = 0; e < elems; ++e)
            {
              c.uvari();
              if (c.bad)
              {
                return paleo::VoidResult::error(QStringLiteral("dlis.fdata_error"), QCoreApplication::translate("DlisParser", "帧 %1 于通道 %2 处截断")
                               .arg(ref.id, chRef.id));
              }
            }
            continue;
          }
          if (fixed <= 0)
          {
            return paleo::VoidResult::error(QStringLiteral("dlis.fdata_error"), QCoreApplication::translate(
                             "DlisParser", "通道 %1 表示码 %2 无固定宽度，无法跳过槽位")
                           .arg(chRef.id)
                           .arg(ch.repc));
          }
          // 宽度用 64 位计算并先验余量：int 乘法可回绕成负值，而
          // skip(负数) 的 need() 恒真会让游标回退到缓冲区之前（越界读）。
          if (fixed <= 0 || elems < 0 ||
              elems > (std::numeric_limits<qint64>::max() / qint64(fixed)) ||
              elems > (qint64(c.left()) / qint64(fixed)))
          {
            return paleo::VoidResult::error(QStringLiteral("dlis.fdata_error"), QCoreApplication::translate("DlisParser", "帧 %1 于通道 %2 处截断")
                         .arg(ref.id, chRef.id));
          }
          const qint64 slotBytes = elems * qint64(fixed);
          if (slotBytes > std::numeric_limits<int>::max())
          {
            return paleo::VoidResult::error(QStringLiteral("dlis.fdata_error"), QCoreApplication::translate("DlisParser", "帧 %1 于通道 %2 处截断")
                         .arg(ref.id, chRef.id));
          }
          c.skip(int(slotBytes));
          if (c.bad)
          {
            return paleo::VoidResult::error(QStringLiteral("dlis.fdata_error"), QCoreApplication::translate("DlisParser", "帧 %1 于通道 %2 处截断")
                         .arg(ref.id, chRef.id));
          }
          continue;
        }
        const double v = readNumeric(c, ch.repc);
        if (c.bad)
        {
          return paleo::VoidResult::error(QStringLiteral("dlis.fdata_error"), QCoreApplication::translate("DlisParser", "帧 %1 于通道 %2 处截断")
                         .arg(ref.id, chRef.id));
        }
        values[ck].append(v);
      }
      if (c.left() > 0)
        addIssue(issues, LasIssue::Severity::Warning, LasIssue::Category::Format,
                 QCoreApplication::translate("DlisParser", "帧 %1（帧号 %2）有 %3 字节残余——畸形帧边界，"
                                "已按帧布局解出全部通道")
                     .arg(ref.id)
                     .arg(frameNo)
                     .arg(c.left()));
      return paleo::VoidResult::ok({});
    }
  };

  inline   QString indexBasisFor(const Walker &w)
  {
    const FrameState fr = w.frames.value(w.firstDataFrameKey);
    if (fr.indexType == QLatin1String("BOREHOLE-DEPTH"))
      return QStringLiteral("MD");
    if (fr.indexType == QLatin1String("VERTICAL-DEPTH"))
      return QStringLiteral("TVD");
    if (fr.indexType == QLatin1String("TIME"))
      return QStringLiteral("TIME");
    if (fr.indexType.isEmpty())
    {
      // INDEX-TYPE 缺失：按索引道单位判定时间轴，否则如实未知
      if (!fr.channels.isEmpty())
      {
        const ChannelState ch = w.channels.value(obnameKey(fr.channels.first()));
        if (paleo::wellnumeric::isTimeIndexUnit(ch.units) ||
            paleo::wellnumeric::isTimeIndexMnemonic(ch.name.id))
          return QStringLiteral("TIME");
      }
    }
    return QString(); // 未知：不冒充
  }

  // 组装目录（parseHeader 与 parse 共用；目录口径 = 冻结于首帧的主帧通道）
  inline   QStringList catalogNames(const Walker &w)
  {
    QStringList names;
    if (w.firstDataFrameKey.isEmpty())
      return names;
    const FrameState fr = w.frames.value(w.firstDataFrameKey);
    for (const DlisParser::Obname &chRef : fr.channels)
    {
      const ChannelState ch = w.channels.value(obnameKey(chRef));
      qint64 elems = 1;
      // 维度非法/溢出的通道同非标量口径不进白名单（consumeFdata 已在帧
      // 级如实报错）。
      if (!dimProduct(ch.dimension, &elems))
        continue;
      // 与 consumeFdata 同口径：固定宽数值 + UVARI/ORIGIN 可变宽数值码。
      if (elems == 1 && whitelistedScalarNumeric(ch.repc))
        names.append(chRef.id);
    }
    return names;
  }

  inline   LasIssue truncatedIssue(const QString &where)
  {
    LasIssue issue;
    issue.severity = LasIssue::Severity::Error;
    issue.category = LasIssue::Category::Truncated;
    issue.message = where;
    return issue;
  }


  paleo::VoidResult parseEflr(const uchar *data, int size, ElSet &out);
  paleo::Result<DlisWalkResult> walk(QIODevice &f, Walker &w, bool stopAtFirstFdata,
                                     QList<LasIssue> *issues);

} // namespace paleo::dlis_detail
