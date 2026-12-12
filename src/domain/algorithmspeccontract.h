// 层：数据
// domain/algorithmspeccontract.h — 算法原子契约类型（不含注册表）。
// #986：Processing spec/provider/实现工厂由 algorithms 持有；services 的
// AlgorithmSpecRegistry 只做全算法目录投影，依赖方向保持 algorithms/services → domain。
#pragma once

#include "algorithmparamcontract.h"

#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QVector>
#include <functional>

// 端口：图层型 / 文件型 / 隐藏约定（如 LOCAL_GRID_WKT）。
struct AlgoPort
{
  QString id;     // Processing 参数名或约定键（INPUT / OUTPUT / LOCAL_GRID_WKT）
  QString kind;   // raster | vector | table | scalar | file | string
  QString label;  // Processing 用户可见标签；空 = id
  QString processingType; // feature_source | raster_layer | multiple_layers | extent |
                          // raster_destination | vector_destination | output_string；空 = 按 kind 推导
  QString role;   // 可选：对齐 RoleRegistry / catalog role 的提示
  QString geometryHint; // point | line | polygon | ""（非矢量可空）
  bool required = true;
  bool hidden = false; // true：编排注入，通常不在 initAlgorithm 登记
  int cardinalityMin = -1; // -1：由 required 推导
  int cardinalityMax = 1;
  QString unit;
  QString axis;
  QString verticalDatum;
  QVariantMap constraints;

  int effectiveCardinalityMin() const { return cardinalityMin >= 0 ? cardinalityMin : (required ? 1 : 0); }
};

enum class AlgorithmExecutionShape {
  Unspecified = 0,
  Scalar,
  Batch,
  FiniteHalo,
  WholeTrace,
  Reduction,
  GlobalNode
};

enum class AlgorithmReproducibility {
  Unspecified = 0,
  Deterministic,
  Tolerance,
  Nondeterministic
};

// Capability 暴露/种类词表原本只在 capabilityspec.h；#986 后 1:1 算法能力的
// 绑定也住在 AlgorithmSpec，因此词表上移到这里。capabilityspec.h 继续原样
// re-export（include 本头），调用方无需改类型名。
enum class CapabilityKind { Query, Command, Compute, Workflow };

enum class CapabilityExposure { Internal, LegacyAdapter, Callable, Unavailable };

// 算法 ↔ capability 的 1:1 绑定。capabilityId 为空表示该算法不直接开放
// capability；非空时 CapabilityRegistry 派生对应行，取消/恢复/算法版本从
// AlgorithmSpec 本体继承，publishEffect/operatorShapes 空值按 exposure 与
// executionShape 推导。
struct AlgorithmCapabilityBinding
{
  QString capabilityId;
  int contractVersion = 1;
  CapabilityKind kind = CapabilityKind::Compute;
  CapabilityExposure exposure = CapabilityExposure::Internal;
  QString exposureReason;
  QStringList aliases;
  QString publishEffect;      // 空：Callable → optional，其余 → none
  bool restartable = true;
  QStringList operatorShapes; // 空：由 AlgorithmSpec.executionShape 派生
  unsigned executionEffects = 0;
};

// 执行上下文形状（P1+ 执行面使用；P0 仅声明）。
struct AlgorithmRunContext
{
  QString projectDir;
  QString localGridWkt;
  std::function<bool()> cancelled;
  std::function<void( double, QString )> progress;
};

// 单份产出工件（publishArtifacts 消费）。
struct AlgorithmOutputArtifact
{
  QString portId;
  QString absolutePath;
  QString suggestedAssetType;
  QString suggestedDisplayName;
  QVariantMap extra;
  QStringList parentPortIds; // dependencies inside the same atomic output set
};

struct AlgorithmRunResult
{
  bool ok = false;
  QString error;
  QVector<AlgorithmOutputArtifact> artifacts;
  QVariantMap diagnostics;
};

struct AlgorithmSpec
{
  QString id;          // "paleo:paleo_constraint_idw"
  QString displayName;
  QString engine;      // processing | native_cpp | onnx
  QVector<AlgoPort> inputs;
  QVector<AlgoPort> outputs;
  QVector<AlgorithmParamField> params; // 复用 schema 字段类型
  bool complete = false;               // false = TODO/桩，仅占位 id。不等于 Agent 可调用。
  int contractVersion = 1;
  QString implementationVersion = QStringLiteral("1");
  int paramSchemaVersion = 1;
  AlgorithmExecutionShape executionShape = AlgorithmExecutionShape::Unspecified;
  AlgorithmReproducibility reproducibility = AlgorithmReproducibility::Unspecified;
  bool cancelSupported = false;
  bool resumeSupported = false;

  // Processing 投影。#986 第一批：specDriven=true 的算法由这些元数据直接
  // 生成 initAlgorithm；processingOrder 保留 inputs/params/destination outputs
  // 的交错顺序（Processing 对话框与旧冻结契约可见）。顺序表为空时退化为
  // processingParameterNames() 的分组顺序。
  QStringList processingOrder;
  bool processingSpecDriven = false;

  // 1:1 capability 绑定；capabilityId 空 = 不派生 capability 行。
  AlgorithmCapabilityBinding capability;

  // 应 ⊆ initAlgorithm(addParameter) 参数名的键：
  // 非 hidden 输入 + params.key + 目的地型输出（raster/vector/file/table）。
  // 不含 hidden（LOCAL_GRID_WKT），不含诊断型 string 输出（addOutput）。
  QStringList processingParameterNames() const
  {
    QStringList names;
    auto push = [&names]( const QString &id ) {
      if ( !names.contains( id ) )
        names.append( id );
    };
    for ( const AlgoPort &p : inputs )
    {
      if ( !p.hidden )
        push( p.id );
    }
    for ( const AlgorithmParamField &f : params )
      push( f.key );
    const QStringList destKinds = { QStringLiteral( "raster" ), QStringLiteral( "vector" ),
                                    QStringLiteral( "file" ), QStringLiteral( "table" ) };
    for ( const AlgoPort &p : outputs )
    {
      if ( !p.hidden && destKinds.contains( p.kind ) )
        push( p.id );
    }
    return names;
  }

  // hidden 输入约定（如 LOCAL_GRID_WKT），不要求出现在 initAlgorithm。
  QStringList hiddenParameterNames() const
  {
    QStringList names;
    for ( const AlgoPort &p : inputs )
    {
      if ( p.hidden )
        names.append( p.id );
    }
    for ( const AlgoPort &p : outputs )
    {
      if ( p.hidden )
        names.append( p.id );
    }
    return names;
  }

  QStringList paramKeys() const
  {
    QStringList keys;
    keys.reserve( params.size() );
    for ( const AlgorithmParamField &f : params )
      keys.append( f.key );
    return keys;
  }
};
