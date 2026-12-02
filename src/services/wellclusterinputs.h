// 层：数据
// services/wellclusterinputs.h — M1 受控 SDK 读窗、原始行映射、冻结快照与认证模型读取。
#pragma once

#include "domain/documentsource.h"
#include "wellclustercontract.h"

#include <QByteArray>
#include <QVector>

#include <cstdint>
#include <functional>
#include <vector>

namespace paleo::well_cluster
{

// 冻结数值快照：N 个原始请求行 × d 个有序特征；MD(m) 只作行坐标。
struct FrozenClusterSnapshot
{
  std::vector<double> mdM;                  // N
  std::vector<std::vector<double>> values;  // d × N
  std::vector<std::vector<quint8>> quality; // d × N（SDK 质量位，仅 0..7）
  std::vector<quint8> valid;                // N：全部特征有限且非缺测为 1
  QByteArray modelBytes;                    // APPLY：认证复制的原 FIT MODEL 字节；FIT 为空
  int rows() const { return int( mdM.size() ); }
  int features() const { return int( values.size() ); }
};

// 认证模型身份（owner 线程从授权记录与 manifest 解析；worker 内经 AuthenticatedArtifactReader 读取）
struct ModelArtifactIdentity
{
  QString scopeKey;
  QString absolutePath;
  QString sha256;
  qint64 byteSize = 0;
};

// Worker 线程物化不可变数值快照（只收值快照，不触碰 Catalog/Session/Widget）。
// apply 时先按 modelIdentity 认证读取并复制 FIT MODEL 字节，再读取曲线窗。
QString materializeWellClusterPlan( const QString &modelDirectory, const QString &projectDir,
                                    const QVector<document::SourceRecord> &sources,
                                    const ModelArtifactIdentity &modelIdentity, WellClusterPlan *plan,
                                    const BudgetCallbacks &budget, const std::function<bool()> &cancelled );

// 只读校验并解码冻结快照；compute-only 仅从此处读取数值输入。
QString verifyWellClusterSnapshot( const QString &projectDir, const WellClusterPlan &plan );
QString readWellClusterSnapshot( const QString &projectDir, const WellClusterPlan &plan, FrozenClusterSnapshot *out );

// 经 AuthenticatedArtifactReader 分页认证读取 FIT MODEL（≤ kMaxModelReadPages 页，逐页 ≤ kReadPageBytes）。
QString readAuthenticatedModel( const ModelArtifactIdentity &identity, QByteArray *bytes,
                                const std::function<bool()> &cancelled );

// 行有效性判定（与物化/解码共用同一口径）。
bool rowIsValid( const FrozenClusterSnapshot &snapshot, int row );

} // namespace paleo::well_cluster
