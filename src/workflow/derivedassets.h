// 层：功能
#pragma once
#include <QDateTime>
#include <QHash>
#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <QVector>
#include <functional>

class DataCatalog;
struct AlgorithmSpec;

// workflow/ — 派生产物落位 + DERIVED 版本登记（T26；PROJECT_AREA_PLAN L1057）。
// 厚度栅格 / wells.thickness GeoJSON / ONNX 预测 / 约束 IDW / 融合 / 相多边形
// 等派生输出不再写 QDir::temp()（重启即死链，autoplan pass-2 H4 审计），而是
// catalog 受管的 <projectDir>/artifacts/derived/{asset_id}/{version_id}/{filename}
// 并登记 DERIVED 版本：
//   · 资产按 (type, displayName) find-or-create——同一层位厚度栅格重复计算
//     产生同一资产的递增版本，而不是每次一个新资产；
//   · 版本不可变：每次计算发新 ver id（versionNumber = 该资产当前最大 +1），
//     commit 成功后文件置只读（与 import 的 DERIVED 栅格同一纪律）；
//   · provenance：parentVersionIds = 输入版本（如厚度栅格父版本 = D61/D62
//     时间栅格版本），sha256 落库，extra 记生成参数。
// 注册器不持有 catalog（app 里共享 DataImportService 的同一实例——catalog.json
// 是整文件重写，两个实例交错写会互相覆盖）。
struct DerivedStaging
{
  QString absolutePath;  // 落盘目标（父目录已建）
  QString relativePath;  // catalog 版本 path（"artifacts/derived/..."，工程相对）
  QString assetId;
  QString versionId;
  int versionNumber = 0;
  QString expectedVersionId; // strict set publication CAS; legacy commit is unchanged
  // 延迟建资产的预留信息随 staging 本体走（跨注册器实例可见）：任务中心
  // 作业 prepare 阶段用局部 registrar stage、publish 阶段用另一实例 commit
  //（constraintfactorjobs_localdirection/_geostat 先例）——预留态不能只放
  // 注册器私有成员。空 reservedType = 资产已在 catalog（stage 时即找到）。
  QString reservedType;
  QString reservedDisplayName;
  QString reservedFormat;
  bool isValid() const { return !absolutePath.isEmpty(); }
};

// Attested on the worker after closing output providers. Publication only
// validates identity; it never re-reads a multi-gigabyte raster on the UI
// thread.
struct DerivedFileFingerprint {
  QString path, sha256;
  qint64 size = -1;
  QDateTime modified;
  static DerivedFileFingerprint read(const QString &path,
                                     const std::function<bool()> &cancelled,
                                     QString *error);
  bool matches(const QString &path) const;
};
Q_DECLARE_METATYPE(DerivedFileFingerprint)

struct DerivedPreparedMember {
  QString portId;
  DerivedStaging staging;
  DerivedFileFingerprint fingerprint;
  QVariantMap extra;
  QStringList parentPortIds;
};
struct DerivedPreparedSet {
  QString id, algorithmId;
  QVector<DerivedPreparedMember> members;
  int publicationSchema = 1;
  QString documentId, operationId, requestHash, planHash, storeGeneration;
};
struct DerivedPublishedMember {
  QString portId, assetId, versionId, relativePath, sha256;
};
struct DerivedOutputSetReceipt {
  bool ready = false;
  QString id, algorithmId, code, error;
  QVector<DerivedPublishedMember> members;
  QVariantMap publication; // v2 immutable receipt; legacy shape remains unchanged
  QVariantMap toVariantMap() const;
};

class DerivedAssetRegistrar
{
  public:
    DerivedAssetRegistrar() = default;
    DerivedAssetRegistrar( DataCatalog *catalog, const QString &projectDir );

    bool isBound() const { return m_catalog != nullptr; }
    QString projectDir() const { return m_projectDir; }

    // 计算受管落位：find-or-create 资产、预分配版本 id、建目录。fileName 与
    // displayName 参与受管路径段，非法段（isSafePathSegment）→ 空 staging + error。
    DerivedStaging stage( const QString &assetType, const QString &displayName,
                          const QString &fileName, QString *error = nullptr );

    // 文件已写到 staging.absolutePath 后登记 DERIVED 版本。先验证指纹/SHA
    // 与所有父版本，再原子提交资产+版本；失败不留下零版本资产。缺省补齐
    // paleo_evidence_v1，新版本只读；历史证据从不就地升级/覆盖。
    // committed（可选）：回传实际落位（归并到既有同名资产时 assetId/
    // absolutePath/relativePath 为迁入后的真实值，WF-06-F05）。
    bool commit(const DerivedStaging &st, const QStringList &parentVersionIds,
                const QString &sourceUri, const QVariantMap &extra,
                QString *error = nullptr,
                const DerivedFileFingerprint *fingerprint = nullptr,
                DerivedStaging *committed = nullptr);

    // 算法没有尊重预置 OUTPUT、把文件写到了别处时：先拷进受管路径再 commit。
    // actualPath == staging 路径时等价于 commit。
    bool commitExternal(const DerivedStaging &st, const QString &actualPath,
                        const QStringList &parentVersionIds,
                        const QString &sourceUri, const QVariantMap &extra,
                        QString *error = nullptr,
                        const DerivedFileFingerprint *fingerprint = nullptr,
                        DerivedStaging *committed = nullptr);

    // Strict, single-Catalog output set. All worker-prepared files and parents
    // are validated before mutation; ready is returned only after outer flush.
    // No copying/hashing or implicit name-based target merging on this path.
    bool commitSet(const AlgorithmSpec &spec, const DerivedPreparedSet &prepared,
                   const QStringList &parentVersionIds, const QString &sourceUri,
                   const QVariantMap &extra, DerivedOutputSetReceipt &receipt);

    // 绝对/工程相对路径 → catalog 版本 id（父版本 provenance 用）。
    // 无匹配的路径不出现在结果里（缺父版本不伪造）。
    QStringList parentVersionIdsFor( const QStringList &paths ) const;

    // 发布后回读实际落位（归并到既有同名资产后 st 的路径/资产 id 已失效，WF-06-F05）。
    DerivedStaging committedPlacement( const DerivedStaging &st,
                                       const QString &fallbackPath = {} ) const;

  private:
    DataCatalog *m_catalog = nullptr;
    QString m_projectDir;
    QHash<QString, int> m_pending; // assetId → 已 stage 未 commit 的最大版本号
    // 延迟建资产（goal/core-deepening A-R4）：stage 只「find-or-reserve」，新
    // 资产的 addAsset 推迟到 commit——计算取消/失败不再留下零版本幽灵资产
    //（propertymodelworkflow 取消路径注释所声明的「未 commit 的 staging 随
    // 请求作用域释放」由此成为事实）。同一注册器内同名重复 stage 复用同一
    // 预留 id；commit 期发现外部已建同名资产则迁文件并归并到既有资产。
    struct ReservedAsset
    {
      QString type;
      QString displayName;
      QString format;
    };
    QHash<QString, ReservedAsset> m_reserved;          // assetId → 预留信息
    QHash<QString, QString> m_reservedByName;          // type ∥ name → assetId
};
