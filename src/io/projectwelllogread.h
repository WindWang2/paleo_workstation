// 层：数据
// io 角色：持久化
#pragma once

#include <QList>
#include <QString>
#include <QStringList>

#include "lasdoc.h" // WellLogFormat/LasHeaderInfo/LasCurve/LasDoc/LasIssue（轻契约，不扇出解析实现头）

// io/ — 工程内井曲线持久化感知读门面。
//
// 与 WellLogRead 的边界：
//   - WellLogRead 是纯格式解析分派（LAS/DLIS/LIS/SpreadsheetML/text），
//     不知道 catalog、Data_service native model 或工程绑定；
//   - ProjectWellLogRead 先查 native_model 持久化绑定，命中即按持久化
//     事实读（损坏如实失败，不回退 RAW 掩盖损坏）；未绑定的外部/遗留文件
//     才回落 WellLogRead 纯解析。
//
// 缓存与服务/工作流读工程数据时使用本门面；导入编排检查候选源字节、
// 格式解析器测试与无工程上下文的纯解析直接使用 WellLogRead。
class ProjectWellLogRead
{
  public:
    // 格式嗅探与 formatTag 是纯字节事实；这里只做窄转发，工程消费面不必
    // 为格式标签反向 include 解析实现头 welllogread.h。
    static WellLogFormat detect(const QString &path);
    static QString formatTag(WellLogFormat f);

    static bool readWellInfo(const QString &path, QString &wellName,
                             QString *error = nullptr);
    static bool parse(const QString &path, LasHeaderInfo &header,
                      QList<LasCurve> &curves, QString *error = nullptr,
                      QList<LasIssue> *issues = nullptr);
    static bool parse(const QString &path, WellLogFormat format,
                      LasHeaderInfo &header, QList<LasCurve> &curves,
                      QString *error = nullptr, QList<LasIssue> *issues = nullptr);
    static bool parseHeader(const QString &path, LasHeaderInfo &out,
                            QString *error = nullptr,
                            QList<LasIssue> *issues = nullptr);
    static bool parseHeader(const QString &path, WellLogFormat format, LasHeaderInfo &out,
                            QString *error = nullptr, QList<LasIssue> *issues = nullptr);
    static bool parseCurves(const QString &path, QStringList &curveNames,
                            QList<LasCurve> &curves, QString *error = nullptr,
                            QList<LasIssue> *issues = nullptr);
    static LasDoc parseDoc(const QString &path, QList<LasIssue> *issues = nullptr);
};
