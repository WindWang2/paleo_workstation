// 层：数据
// services/curveexpressioncompiler.h — M4 受限表达式编译适配与分块求值接口。
//
// 只复用纯 C++ 数值核（algorithms/curveexpr.h）：
//   · 强制版本化受限入口（bytes / AST nodes / tree depth / variables / strict decimal）；
//   · 严格要求所有已绑定别名都被表达式实际引用（usedVariables），避免冻结无关来源；
//   · 产出有界规范程序摘要（programDigest）供 compute/恢复重编译核验；
//   · 分块求值（≤1024 行/块）并在块边界检查取消与节点访问预算。
#pragma once

#include "curveexpressioncapabilityspec.h"

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>
#include <memory>

namespace paleo::curveexpr
{
class CompiledExpr;
}

namespace paleo::curve_expr_atom
{

struct CompiledProgram
{
  std::shared_ptr<const paleo::curveexpr::CompiledExpr> expr;
  int nodeCount = 0;
  int maxTreeDepth = 0;
  QStringList usedVariables;
  QString programDigest;
  QString compilerVersion;

  bool isValid() const;
};

struct CompileFailure
{
  QString code;
  qint64 offset = 0;
  QString snippet;
  QString symbol;
  QString message;

  QJsonObject toJson() const;
};

struct ChunkEvalReport
{
  int chunksCompleted = 0;
  qint64 nodeVisitsExecuted = 0;
};

// 校验变量别名：ASCII [A-Za-z_][A-Za-z0-9_]*，1..32 字节，大小写敏感，且不与保留函数冲突。
bool isValidAlias( const QString &alias, QString *code = nullptr );

// 返回受限 DSL 支持的十个固定函数与运算符摘要（只读静态列表）。
QStringList supportedFunctions();
QStringList supportedOperators();

// 使用受限入口编译并核对别名使用完整性；失败时输出有界诊断（不回灌整式/refs）。
bool compileCurveExpression( const QString &expression, const QStringList &declaredAliases,
                             const QString &compilerVersion, CompiledProgram *out,
                             CompileFailure *failure );

// 对同一已编译程序按 ≤1024 行/块求值，块间检查取消与节点访问总预算。
QString evaluateCurveExpressionChunked( const CompiledProgram &program, int sampleCount,
                                      const QVector<const double *> &slotArrays,
                                      qint64 maxNodeVisits,
                                      const std::function<bool()> &cancelled,
                                      QVector<double> *out, ChunkEvalReport *report );

} // namespace paleo::curve_expr_atom
