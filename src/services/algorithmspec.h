// 层：数据
// services/algorithmspec.h — 算法原子注册表（P0）。
// 契约类型住在 domain/algorithmspeccontract.h；本头 re-export 并声明目录 API。
// 完整 I/O 规格：inputs/outputs/params/engine。标量字段复用
// AlgorithmParamField（契约见 domain/algorithmparamcontract.h，UI 注册表见 algoparamschema.h）。无 QtWidgets、无 Qgs*。
// 设计：docs/designs/algorithm-atom-contract.md。
// #986 起，Processing 元数据同时驱动 provider 注册与全部 Processing 算法的
// initAlgorithm 投影；capability 绑定也挂在同一份 Spec 上。
#pragma once

#include "../domain/algorithmspeccontract.h"
#include "algoparamschema.h"

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

class AlgorithmSpecRegistry
{
  public:
    static bool knows( const QString &algorithmId );
    static AlgorithmSpec spec( const QString &algorithmId ); // 未知 → id 空、complete false
    // 版本不匹配时 id 为空，不回落到最新版。
    static AlgorithmSpec specAtVersion( const QString &algorithmId, int contractVersion );
    static QStringList knownIds();
    // I5 只读枚举接缝：既有 allSpecs 的纯值全版本投影（同一注册次序）。
    // knownIds 可重复、spec 只取首项；多版本条目在此逐条可见、不合并。
    // 旧 knownIds/spec/specAtVersion 语义不变；I1/I2 新版本仍走 allSpecs
    // 工厂追加，不要求改用本 API。
    static QVector<AlgorithmSpec> allSpecsProjection();
    // complete==true 的 id（12 Processing + P4 native 入口）
    static QStringList completeIds();
    // 任务中心用：非 hidden 输入/输出「id(kind)」摘要；未知 id → 空串。
    static QString portSummaryText( const QString &algorithmId );
};
