// 层：数据
// io 角色：解析
// PR-2.4：自 dlisparser.cpp 析出——走查主循环 walk。函数体逐字搬迁。
#include "dlisparser_internal.h"

namespace paleo::dlis_detail
{

  // 走查主循环。stopAtFirstFdata = parseHeader 模式。
  paleo::Result<DlisWalkResult> walk(QIODevice &f, Walker &w, bool stopAtFirstFdata,
                                     QList<LasIssue> *issues)
  {
    ByteSource src(f);
    // ---- SUL：前 200 字节内找 80 字节 RECORD 标签 ----
    if (!src.ensure(80))
    {
      return paleo::Result<DlisWalkResult>::error(QStringLiteral("dlis.walk_error"), QCoreApplication::translate("DlisParser", "文件不足 80 字节，无 DLIS 存储标签"));
    }
    int sulOff = -1;
    const int scanMax = qMin(src.buffered(), 200);
    const uchar *scan = src.ptr();
    for (int o = 0; o + 80 <= scanMax; ++o)
    {
      const bool rev = scan[o + 4] == 'V' && scan[o + 5] >= '0' && scan[o + 5] <= '9' &&
                       scan[o + 6] == '.' && scan[o + 7] >= '0' && scan[o + 7] <= '9' &&
                       scan[o + 8] >= '0' && scan[o + 8] <= '9';
      const bool rec = scan[o + 9] == 'R' && scan[o + 10] == 'E' && scan[o + 11] == 'C' &&
                       scan[o + 12] == 'O' && scan[o + 13] == 'R' && scan[o + 14] == 'D';
      if (rev && rec)
      {
        sulOff = o;
        break;
      }
    }
    if (sulOff < 0)
    {
      return paleo::Result<DlisWalkResult>::error(QStringLiteral("dlis.walk_error"), QCoreApplication::translate("DlisParser", "前 %1 字节未找到 DLIS 存储标签（SUL）")
                         .arg(scanMax));
    }
    if (sulOff > 0)
      addIssue(issues, LasIssue::Severity::Info, LasIssue::Category::Format,
               QCoreApplication::translate("DlisParser", "SUL 前有 %1 字节杂数据，已跳过").arg(sulOff));
    src.advance(sulOff + 80);

    // ---- VR / LRS 循环 ----
    // RP66 §2.2.3：一个 VR 装整数个 LRS——这些段可来自多个 LR，一个 LR 也
    // 可跨多个 VR 分段（前驱/后继位 0x40/0x20）。段流跨 VR 边界累积进
    // lrBuf，遇无后继段即分派，随后在同一 VR 内继续读下一个 LRS。
    bool stopped = false;
    QByteArray lrBuf;
    int lrType = -1;
    bool explicitRec = false;
    bool encryptedRec = false;
    bool firstSeg = true;
    bool continuation = false; // 上段带后继位：期待下一段（可跨 VR）带前驱位
    while (!stopped)
    {
      if (src.atEnd())
        break;
      if (!src.ensure(4))
      {
        if (issues)
          issues->append(truncatedIssue(QCoreApplication::translate("DlisParser", "可见记录头截断")));
        return paleo::Result<DlisWalkResult>::error(QStringLiteral("dlis.walk_error"), QCoreApplication::translate("DlisParser", "文件在可见记录头处截断"));
      }
      const uchar *vh = src.ptr();
      const quint16 vrLen = quint16(vh[0]) << 8 | quint16(vh[1]);
      const uchar mark = vh[2];
      const uchar ver = vh[3];
      src.advance(4);
      if (mark != 0xFF || ver != 0x01)
      {
        return paleo::Result<DlisWalkResult>::error(QStringLiteral("dlis.walk_error"), QCoreApplication::translate("DlisParser", "可见记录头非法（0x%1 0x%2，期待 0xFF 0x01）")
                       .arg(mark, 2, 16, QLatin1Char('0'))
                       .arg(ver, 2, 16, QLatin1Char('0')));
      }
      if (vrLen < 4)
      {
        return paleo::Result<DlisWalkResult>::error(QStringLiteral("dlis.walk_error"), QCoreApplication::translate("DlisParser", "可见记录长度 %1 非法").arg(vrLen));
      }
      const qint64 vrEnd = src.offset() + vrLen - 4;

      // ---- LRS 循环：一个 VR 内可装多个 LR 的段（多 LR 打包）----
      while (src.offset() < vrEnd)
      {
        if (!src.ensure(4))
        {
          if (issues)
            issues->append(truncatedIssue(QCoreApplication::translate("DlisParser", "逻辑记录段头截断")));
          return paleo::Result<DlisWalkResult>::error(QStringLiteral("dlis.walk_error"), QCoreApplication::translate("DlisParser", "文件在逻辑记录段头处截断"));
        }
        const uchar *lh = src.ptr();
        const quint16 segLen = quint16(lh[0]) << 8 | quint16(lh[1]);
        const uchar attrs = lh[2];
        const uchar type = lh[3];
        src.advance(4);
        if (segLen < 4)
        {
          return paleo::Result<DlisWalkResult>::error(QStringLiteral("dlis.walk_error"), QCoreApplication::translate("DlisParser", "逻辑记录段长 %1 非法").arg(segLen));
        }
        if ((attrs & 0x40) && !continuation)
        {
          // 段声明前驱却无待续 LR——分段状态与字节流不一致（结构损坏）
          return paleo::Result<DlisWalkResult>::error(QStringLiteral("dlis.walk_error"), QCoreApplication::translate("DlisParser", "逻辑记录段带前驱位但无待续逻辑记录"));
        }
        if (continuation && !(attrs & 0x40))
        {
          // 上一段已声明后继，本段却不是前驱——不得把新 LR 静默拼进 lrBuf
          return paleo::Result<DlisWalkResult>::error(QStringLiteral("dlis.walk_error"), QCoreApplication::translate("DlisParser", "逻辑记录段有后继但下一段无前驱位"));
        }
        qint64 bodyLen = segLen - 4;
        qint64 roomInVr = vrEnd - src.offset();
        if (bodyLen > roomInVr)
        {
          return paleo::Result<DlisWalkResult>::error(QStringLiteral("dlis.walk_error"), QCoreApplication::translate("DlisParser", "逻辑记录段（%1 字节）越过可见记录边界")
                         .arg(segLen));
        }
        if (!src.ensure(int(bodyLen)))
        {
          if (issues)
            issues->append(truncatedIssue(QCoreApplication::translate("DlisParser", "逻辑记录段体截断")));
          return paleo::Result<DlisWalkResult>::error(QStringLiteral("dlis.walk_error"), QCoreApplication::translate("DlisParser", "文件在逻辑记录段体处截断（%1 字节）").arg(bodyLen));
        }
        if (firstSeg)
        {
          lrType = type;
          explicitRec = attrs & 0x80;
          encryptedRec = attrs & 0x10;
          firstSeg = false;
        }
        if (encryptedRec)
        {
          // 白名单：加密记录——段体按长度推进保持同步，整 LR 跳过
          src.advance(int(bodyLen));
        }
        else
        {
          // #467：后继链拼接预算——与 parse() 整读上限同口径。恶意「全后继位
          // + 无 FDATA」文件靠头扫描不受文件大小闸保护，必须在累积越界处
          // 即拒收，不得把整个文件读进单个 QByteArray。
          if (lrBuf.size() + bodyLen > LasParser::fileSizeLimit())
          {
            if (issues)
            {
              LasIssue issue;
              issue.severity = LasIssue::Severity::Error;
              issue.category = LasIssue::Category::Oversize;
              issue.message = QCoreApplication::translate("DlisParser", 
                  "逻辑记录跨段累积 %1 字节超过整读上限（%2 字节）——"
                  "拒绝无界拼接（Oversize）")
                                   .arg(lrBuf.size() + bodyLen)
                                   .arg(LasParser::fileSizeLimit());
              issues->append(issue);
            }
            return paleo::Result<DlisWalkResult>::error(QStringLiteral("dlis.walk_error"), QCoreApplication::translate("DlisParser", "逻辑记录累积超过整读上限（Oversize）"));
          }
          // 段体（尾随 trailer 剥离前）读入 lrBuf
          lrBuf.append(reinterpret_cast<const char *>(src.ptr()), int(bodyLen));
          src.advance(int(bodyLen));
          // trailer 自尾部剥：pad / traillen / checksum
          int trim = 0;
          if (attrs & 0x04)
            trim += 2; // checksum
          if (attrs & 0x02)
            trim += 2; // trailing length
          if (attrs & 0x01)
          {
            // padcount 位于段尾（含上述 trim 之后的位置起算：从最尾剥）。
            // RP66 口径（与 dlisio 一致）：计数含计数字节自身——总剥除 =
            // padcount + checksum/traillen，旧实现的 +1 会把段体末字节多剥掉。
            const int padPos = lrBuf.size() - trim - 1;
            if (padPos < 0)
            {
              return paleo::Result<DlisWalkResult>::error(QStringLiteral("dlis.walk_error"), QCoreApplication::translate("DlisParser", "填充字节计数越界（段长 %1）").arg(segLen));
            }
            const uchar padCount = uchar(lrBuf.at(padPos));
            trim += int(padCount);
          }
          // A-02（full-audit-20261021）：本段 trailer 只能消耗本段体——
          // lrBuf 是跨段累计缓冲，仅按总量校验会让损坏的 padcount 把前段
          // 字节一并切掉（姊妹实现 lisparser.cpp 的 PR 段是段内扣除口径）。
          if (trim > lrBuf.size() || trim > int(bodyLen))
          {
            return paleo::Result<DlisWalkResult>::error(QStringLiteral("dlis.walk_error"), QCoreApplication::translate("DlisParser", "段尾（校验/尾长/填充）越界（段长 %1）")
                         .arg(segLen));
          }
          if (attrs & 0x04)
          {
            // RP66：校验和在尾长之前，覆盖段头+体+填充，不含校验和与尾长。
            const int trailLenBytes = (attrs & 0x02) ? 2 : 0;
            const int csumAt = lrBuf.size() - trailLenBytes - 2;
            if (csumAt < lrBuf.size() - int(bodyLen))
            {
              return paleo::Result<DlisWalkResult>::error(QStringLiteral("dlis.walk_error"), QCoreApplication::translate("DlisParser", "逻辑记录段校验和位置越界（段长 %1）")
                             .arg(segLen));
            }
            const uchar *stored = reinterpret_cast<const uchar *>(lrBuf.constData()) + csumAt;
            const quint16 declared = (quint16(stored[0]) << 8) | quint16(stored[1]);
            QByteArray covered;
            covered.resize(4 + (csumAt - (lrBuf.size() - int(bodyLen))));
            uchar *dst = reinterpret_cast<uchar *>(covered.data());
            dst[0] = uchar(segLen >> 8);
            dst[1] = uchar(segLen);
            dst[2] = attrs;
            dst[3] = type;
            const int bodyCovered = covered.size() - 4;
            memcpy(dst + 4,
                   lrBuf.constData() + (lrBuf.size() - int(bodyLen)),
                   size_t(bodyCovered));
            const quint16 actual = paleo::io_detail::cyclicChecksum16(
                reinterpret_cast<const uchar *>(covered.constData()), covered.size());
            if (actual != declared)
            {
              return paleo::Result<DlisWalkResult>::error(QStringLiteral("dlis.walk_error"), QCoreApplication::translate(
                             "DlisParser", "逻辑记录段校验和不匹配（声明 0x%1，计算 0x%2）")
                             .arg(declared, 4, 16, QLatin1Char('0'))
                             .arg(actual, 4, 16, QLatin1Char('0')));
            }
          }
          lrBuf.chop(trim);
        }
        continuation = attrs & 0x20;
        if (continuation)
          continue; // LR 未完：续读同 VR 下一段，或跨 VR 读下一可见记录

        // ---- 分派（无后继段：LR 至此完整）----
        if (encryptedRec)
        {
          addIssue(issues, LasIssue::Severity::Warning, LasIssue::Category::Format,
                   QCoreApplication::translate("DlisParser", "逻辑记录类型 %1 加密——跳过（白名单：加密记录）")
                       .arg(lrType));
        }
        else if (explicitRec)
        {
          if (lrType == 0 && w.sawFirstFhlr)
          {
            if (!w.multiLfNoted)
            {
              w.multiLfNoted = true;
              addIssue(issues, LasIssue::Severity::Warning, LasIssue::Category::Truncated,
                       QCoreApplication::translate("DlisParser", "遇第二个文件头（多逻辑文件）——只读第一个逻辑文件"
                                      "（白名单：多逻辑文件）"));
            }
            return paleo::Result<DlisWalkResult>::ok(DlisWalkResult::StoppedAtNextFile);
          }
          if (lrType == 0)
            w.sawFirstFhlr = true;
          ElSet set;
          const paleo::VoidResult eflrRes = parseEflr(
              reinterpret_cast<const uchar *>(lrBuf.constData()), lrBuf.size(), set);
          if (!eflrRes)
          {
            return paleo::Result<DlisWalkResult>::error(
                QStringLiteral("dlis.eflr_error"),
                QCoreApplication::translate("DlisParser", "EFLR（类型 %1）解析失败：%2")
                    .arg(lrType)
                    .arg(eflrRes.message()));
          }
          w.consumeEflr(lrType, set, issues);
        }
        else
        {
          if (lrType == 0)
          {
            w.sawAnyFdata = true;
            const paleo::VoidResult fdataRes = w.consumeFdata(
                reinterpret_cast<const uchar *>(lrBuf.constData()), lrBuf.size(), issues);
            if (!fdataRes)
              return paleo::Result<DlisWalkResult>::error(fdataRes.code(), fdataRes.message());
            if (stopAtFirstFdata && !w.firstDataFrameKey.isEmpty())
            {
              // 头部模式：主帧确定即停（目录冻结点已达成）
              stopped = true;
            }
          }
          else if (lrType == 1)
          {
            if (!w.noFormatNoted)
            {
              w.noFormatNoted = true;
              addIssue(issues, LasIssue::Severity::Warning, LasIssue::Category::Format,
                       QCoreApplication::translate(
                           "DlisParser", "NO-FORMAT 记录不读（白名单：RP66 不定义其布局）"));
            }
          }
          else
          {
            return paleo::Result<DlisWalkResult>::error(QStringLiteral("dlis.walk_error"), QCoreApplication::translate(
                           "DlisParser", "隐式记录类型 %1 不在 RP66 v1 定义内（0=FDATA，"
                                      "1=NO-FORMAT）")
                           .arg(lrType));
          }
        }
        lrBuf.clear();
        firstSeg = true;
        if (stopped)
          break;
      }
      if (stopped)
        break;
      // VR 结束而 continuation 仍为真 = LR 跨 VR 分段（前驱/后继位闭合）：
      // 直接读下一个 VR 头继续累积——段必须落在单个 VR 内，VR 头即边界
    }
    if (continuation)
    {
      // 文件结束但 LR 未闭合（末段后继位悬置）——半截 LR 不得当完整数据交出
      if (issues)
        issues->append(truncatedIssue(QCoreApplication::translate("DlisParser", "逻辑记录跨可见记录未闭合")));
      return paleo::Result<DlisWalkResult>::error(QStringLiteral("dlis.walk_error"), QCoreApplication::translate("DlisParser", "文件结束时逻辑记录后继位悬置（跨可见记录未闭合）"));
    }
    return paleo::Result<DlisWalkResult>::ok(DlisWalkResult::Ok);
  }

} // namespace paleo::dlis_detail
