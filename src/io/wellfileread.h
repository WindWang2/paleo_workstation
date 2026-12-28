// 层：数据
// io 角色：持久化
#pragma once

#include <QString>
#include <QVector>

#include "../domain/wellrecords.h" // WellHeadRecord/WellTopRecord/TimeDepthTable/WellParseReport

// io/ — 工程内井表持久化感知读门面。
//
// committed native versions 经 Data_service native model 读取；未绑定的
// legacy/external 文件回落 wellfileparsers.h 的纯文本解析。绑定模型损坏时
// 如实失败，不回退 RAW 掩盖损坏。纯格式/文本解析测试与无工程上下文调用
// 不依赖本头。

bool readWellHeads(const QString &path, QVector<WellHeadRecord> &rows,
                   QString *error = nullptr, WellParseReport *report = nullptr);
bool readWellTops(const QString &path, QVector<WellTopRecord> &rows,
                  QString *error = nullptr, WellParseReport *report = nullptr);
bool readTimeDepth(const QString &path, TimeDepthTable &table,
                   QString *error = nullptr, QString *parseNote = nullptr);
// parseNote：解析完成但零可用行（Petrel 整表拒收/全哨兵）时的首个诊断；
// false 仅表示 IO 失败（error 承载）。
bool readDeviation(const QString &path, DeviationTable &table,
                   QString *error = nullptr, QString *parseNote = nullptr);
