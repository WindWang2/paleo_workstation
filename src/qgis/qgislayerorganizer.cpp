// 层：QGIS 封装
#include "qgislayerorganizer.h"

#include "layervocabulary.h"
#include "qgislayerservice.h"
#include "qgisprojectservice.h"
#include "../domain/mappinghorizons.h"

#include <QHash>
#include <QSet>

#include <qgscolorramplegendnode.h>
#include <qgscolorramplegendnodesettings.h>
#include <qgslayertree.h>
#include <qgslayertreegroup.h>
#include <qgslayertreelayer.h>
#include <qgslayertreemodel.h>
#include <qgslayertreenode.h>
#include <qgsmaplayer.h>
#include <qgsproject.h>
#include <qgstextformat.h>

namespace
{
  // 层位组绑定凭据（头文件注释）；用户改组名后仍能认回。
  const QString kHorizonProp = QStringLiteral( "paleoHorizon" );

  QgsProject *organizerProject( QgisProjectService *svc )
  {
    if ( svc )
      return svc->project();
    return QgsProject::instance();
  }

  QString paleoIdOf( const QgsMapLayer *layer )
  {
    return layer ? layer->customProperty( QStringLiteral( "paleoLayerId" ) ).toString()
                 : QString();
  }

  bool isHorizonGroup( QgsLayerTreeNode *node )
  {
    return node && QgsLayerTree::isGroup( node )
           && node->customProperty( kHorizonProp ).isValid();
  }

  QString groupHorizon( QgsLayerTreeNode *node )
  {
    return isHorizonGroup( node ) ? node->customProperty( kHorizonProp ).toString()
                                  : QString();
  }

  // 层位组序：编图层位名单序（浅→深，AreaRules 序即用户心智序）；名单外
  // 层位按名排尾。mappingHorizons() 无工程绑定时返回内置默认——可测。
  int horizonOrder( const QString &horizon )
  {
    const QStringList horizons = mappingHorizons();
    const int idx = horizons.indexOf( horizon );
    return idx >= 0 ? idx : horizons.size();
  }

  // 搬移：clone+insert+remove 保勾选态/自定义属性/图层引用（与
  // LayerTreePanel::moveCurrentNode 同一 QGIS 内部搬移语义）。
  // index 是「原节点已摘除」坐标下的目标位。一律先插后摘：QGIS 注册表桥
  // 在摘节点那一刻查树里还有没有这个图层，没有就排队把图层移出工程——
  // 同父重排若先摘再插，井位等置顶层会在归位后被静默删掉。同父时把下标
  // 换回「原节点仍在」坐标（落在原位之后的 +1）。
  void moveNode( QgsLayerTreeGroup *from, QgsLayerTreeNode *node,
                 QgsLayerTreeGroup *to, int index )
  {
    if ( !from || !node || !to )
      return;
    QgsLayerTreeNode *placed = node->clone();
    if ( from == to && index >= from->children().indexOf( node ) )
      ++index;
    to->insertChildNode( index, placed );
    from->removeChildNode( node );
  }
} // namespace

QgisLayerOrganizer::QgisLayerOrganizer( QgisProjectService *projectSvc,
                                        QgisLayerService *layerSvc, QObject *parent )
  : QObject( parent )
  , m_projectSvc( projectSvc )
  , m_layerSvc( layerSvc )
{
  QgsProject *proj = organizerProject( m_projectSvc );
  if ( !proj )
    return;

  // 新节点先落树根顶部（addMapLayer 默认），归位在同一调用栈内完成——
  // 画布桥/树模型只见终态，无闪烁。拖拽（InternalMove=mimeData 反序列化
  // 克隆+删源）不触发 legendLayersAdded——用户手动摆位不被接管。
  connect( proj, &QgsProject::legendLayersAdded, this,
           [this]( const QList<QgsMapLayer *> &layers ) {
             // 批量加层共享一次声明表快照（declared() 是 sqlite 全表读——
             // 逐层取表会把批量实例化放大成 O(层数×声明数) 次查询，
             // goal7 W3 探针实测；opt-05 补齐本路径漏掉的同一约定）。
             const QVector<LayerDeclaration> decls =
                 m_layerSvc ? m_layerSvc->declared() : QVector<LayerDeclaration>();
             for ( QgsMapLayer *layer : layers )
               placeLayer( layer, &decls );
           } );
  // 声明落单：层位声明先建占位组（§37 懒加载——未实例化层位在树里有名）。
  if ( m_layerSvc )
  {
    connect( m_layerSvc, &QgisLayerService::layerDeclared, this,
             [this]( const QString & ) { ensureHorizonGroups(); } );
    // 兜底：instantiate 尾信号再归位一次（任何在 addMapLayer 后才盖章
    // paleoLayerId 的旧路径也能被收编；幂等，已在位即零开销）。
    connect( m_layerSvc, &QgisLayerService::layerInstantiated, this,
             [this]( const QString &layerId ) {
               if ( QgsMapLayer *layer = m_layerSvc->layer( layerId ) )
                 placeLayer( layer );
             } );
  }
  connect( proj, &QgsProject::layersRemoved, this,
           [this]( const QStringList & ) { pruneVacantGroups(); } );
}

// ---- 秩与分区 ----

int QgisLayerOrganizer::groupRank( const QString &group )
{
  const QString canonical = PaleoLayerVocabulary::canonicalize( group );
  const QString root = PaleoLayerVocabulary::groupRoot( canonical );
  // 约束是持续可见的矢量叠加层，排在不透明因素栅格与相面之上。
  static const QStringList topDown = {
      QStringLiteral( "07_Validation" ),    PaleoLayerVocabulary::kConstraintsGroup,
      QStringLiteral( "06_Reference" ),
      QStringLiteral( "05_PaleoMap" ),      QStringLiteral( "04_SingleFactor" ),
      QStringLiteral( "02_Prediction" ),
      QStringLiteral( "01_Base" ),          QStringLiteral( "00_Data" ) };
  const int idx = topDown.indexOf( root );
  const int base = idx < 0 ? int( topDown.size() ) * 10 : idx * 10;
  // 子路径排在同根组平级成员之前（较小秩次更靠上、最后绘制）：
  // 伴生参考层 > 源汇参考/编辑层 > 其他子组（如 04_SingleFactor/Contours）。
  if ( !canonical.contains( QLatin1Char( '/' ) ) )
    return base;
  if ( canonical == PaleoLayerVocabulary::kCompanionRefGroup )
    return base - 3;
  if ( canonical == PaleoLayerVocabulary::kSourceSinkRefGroup
       || canonical == PaleoLayerVocabulary::kSourceSinkGroup )
    return base - 2;
  return base - 1;
}

QgisLayerOrganizer::Zone QgisLayerOrganizer::zoneFor( const QString &horizon,
                                                    const QString &group )
{
  if ( !horizon.isEmpty() )
    return Zone::HorizonGroup;
  const QString canonical = PaleoLayerVocabulary::canonicalize( group );
  if ( PaleoLayerVocabulary::groupRoot( canonical ) == QLatin1String( "00_Data" ) )
    return Zone::SharedData;
  if ( canonical == PaleoLayerVocabulary::kCompanionRefGroup
       || canonical == PaleoLayerVocabulary::kSourceSinkRefGroup
       || canonical == PaleoLayerVocabulary::kSourceSinkGroup )
    return Zone::SharedOverlay;
  return Zone::SharedFlat;
}

// ---- 归位 ----

void QgisLayerOrganizer::placeLayer( QgsMapLayer *layer, const QVector<LayerDeclaration> *decls )
{
  QgsProject *proj = organizerProject( m_projectSvc );
  if ( !proj || !layer || !m_layerSvc )
    return;
  const QString paleoId = paleoIdOf( layer );
  if ( paleoId.isEmpty() )
    return;

  // 声明表一次取用：declared() 每次调用都是一次 sqlite 全表读——批量
  // 实例化逐层触发本函数时，逐层取表会把归位放大成 O(层数×声明数)
  // 次查询（goal7 W3 探针实测）。调用方已取表（reorganize）就复用。
  const QVector<LayerDeclaration> owned = decls ? QVector<LayerDeclaration>()
                                                : m_layerSvc->declared();
  const QVector<LayerDeclaration> &all = decls ? *decls : owned;
  const LayerDeclaration *decl = nullptr;
  for ( const LayerDeclaration &d : all )
    if ( d.layerId == paleoId )
    {
      decl = &d;
      break;
    }
  if ( !decl )
    return; // 无声明：不接管摆放

  QgsLayerTree *root = proj->layerTreeRoot();
  QgsLayerTreeLayer *node = root ? root->findLayer( layer->id() ) : nullptr;
  if ( !node )
    return;

  QgsLayerTreeGroup *targetParent = nullptr;
  int targetIndex = -1;
  desiredSlot( *decl, node, all, &targetParent, &targetIndex );
  if ( !targetParent || targetIndex < 0 )
    return;

  auto *currentParent = qobject_cast<QgsLayerTreeGroup *>( node->parent() );
  if ( !currentParent )
    return;
  if ( !( currentParent == targetParent
          && targetParent->children().indexOf( node ) == targetIndex ) )
    moveNode( currentParent, node, targetParent, targetIndex ); // 已在位——归位幂等
  slotIntoCustomOrder( root, layer );
}

void QgisLayerOrganizer::syncColorRampLegendTextColor( QgsLayerTreeModel *model,
                                                       const QColor &textColor )
{
  if ( !model || !model->rootGroup() || !textColor.isValid() )
    return;
  const QList<QgsLayerTreeLayer *> layers = model->rootGroup()->findLayers();
  for ( QgsLayerTreeLayer *layerNode : layers )
  {
    const QList<QgsLayerTreeModelLegendNode *> nodes = model->layerLegendNodes( layerNode );
    for ( QgsLayerTreeModelLegendNode *ln : nodes )
    {
      auto *rampNode = qobject_cast<QgsColorRampLegendNode *>( ln );
      if ( !rampNode )
        continue;
      QgsColorRampLegendNodeSettings settings = rampNode->settings();
      QgsTextFormat tf = settings.textFormat();
      if ( tf.color() == textColor )
        continue;
      tf.setColor( textColor );
      settings.setTextFormat( tf );
      rampNode->setSettings( settings );
    }
  }
}

bool QgisLayerOrganizer::slotIntoCustomOrder( QgsLayerTree *root, QgsMapLayer *layer )
{
  if ( !root || !layer || !root->hasCustomLayerOrder() )
    return false;
  QList<QgsMapLayer *> treeOrder;
  for ( QgsLayerTreeLayer *ln : root->findLayers() )
    if ( ln->layer() )
      treeOrder.append( ln->layer() );
  const int self = treeOrder.indexOf( layer );
  if ( self < 0 )
    return false;
  const QList<QgsMapLayer *> before = root->customLayerOrder();
  QList<QgsMapLayer *> order = before;
  order.removeAll( layer );
  int slot = order.size();
  for ( int j = self + 1; j < treeOrder.size(); ++j )
  {
    const int pos = order.indexOf( treeOrder.at( j ) );
    if ( pos >= 0 )
    {
      slot = pos;
      break;
    }
  }
  order.insert( slot, layer );
  if ( order == before )
    return false;
  root->setCustomLayerOrder( order );
  return true;
}

// 受管/非受管分区：Unmanaged（无声明）节点对摆放透明——既不参与区界也
// 不被挤位，用户把手动图层摆在哪它就在哪。
void QgisLayerOrganizer::desiredSlot( const LayerDeclaration &decl,
                                      const QgsLayerTreeLayer *self,
                                      const QVector<LayerDeclaration> &decls,
                                      QgsLayerTreeGroup **parent, int *index )
{
  QgsProject *proj = organizerProject( m_projectSvc );
  QgsLayerTree *root = proj ? proj->layerTreeRoot() : nullptr;
  *parent = nullptr;
  *index = -1;
  if ( !root || !m_layerSvc )
    return;

  QHash<QString, LayerDeclaration> declById;
  declById.reserve( decls.size() );
  for ( const LayerDeclaration &d : decls )
    declById.insert( d.layerId, d );
  auto zoneOfNode = [&declById]( QgsLayerTreeNode *n ) -> Zone {
    if ( isHorizonGroup( n ) )
      return Zone::HorizonGroup;
    auto *ln = qobject_cast<QgsLayerTreeLayer *>( n );
    if ( !ln )
      return Zone::Unmanaged;
    const auto it = declById.constFind( paleoIdOf( ln->layer() ) );
    if ( it == declById.constEnd() )
      return Zone::Unmanaged;
    return zoneFor( it.value().horizon, it.value().group );
  };

  const Zone zone = zoneFor( decl.horizon, decl.group );
  QList<QgsLayerTreeNode *> kids = root->children();
  kids.removeAll( const_cast<QgsLayerTreeLayer *>( self ) ); // 自排除：下标按摘除后坐标

  if ( zone == Zone::SharedData )
  {
    *parent = root;
    // 置顶区：插在首个「受管的非置顶」节点之前（层位组/共享平铺都收）。
    // Unmanaged 跳过——手动层摆在受管区带内不挡归位，也不被挤位。
    for ( int i = 0; i < kids.size(); ++i )
    {
      const Zone z = zoneOfNode( kids.at( i ) );
      if ( z == Zone::SharedOverlay || z == Zone::HorizonGroup || z == Zone::SharedFlat )
      {
        *index = i;
        return;
      }
    }
    *index = kids.size();
    return;
  }

  if ( zone == Zone::SharedOverlay )
  {
    *parent = root;
    const auto overlayRank = []( const LayerDeclaration &d ) {
      int sub = 1;
      if ( d.layerId.endsWith( QLatin1String( ".sources" ) ) )
        sub = 0;
      else if ( d.layerId.endsWith( QLatin1String( ".sinks" ) ) )
        sub = 2;
      return groupRank( d.group ) * 10 + sub;
    };
    const int rank = overlayRank( decl );
    for ( int i = 0; i < kids.size(); ++i )
    {
      const Zone z = zoneOfNode( kids.at( i ) );
      if ( z == Zone::SharedOverlay )
      {
        auto *ln = qobject_cast<QgsLayerTreeLayer *>( kids.at( i ) );
        const auto it = ln ? declById.constFind( paleoIdOf( ln->layer() ) ) : declById.constEnd();
        if ( it != declById.constEnd() && overlayRank( it.value() ) > rank )
        {
          *index = i;
          return;
        }
        continue;
      }
      if ( z == Zone::HorizonGroup || z == Zone::SharedFlat )
      {
        *index = i;
        return;
      }
    }
    *index = kids.size();
    return;
  }

  if ( zone == Zone::SharedFlat )
  {
    *parent = root;
    // 共享平铺区在全部层位组之下：越过 SharedData/HorizonGroup/Unmanaged，
    // 在本区成员上按 groupRank 找首个秩更大者之前插入。
    const auto sharedRank = [](const LayerDeclaration &d) {
      // 底图始终垫底，地形图压在阴影上；刷新/重开也保持确定顺序。
      return d.type == QLatin1String("mbtiles") ? 1000 + (d.layerId.endsWith("hillshade") ? 1 : 0)
                                              : groupRank(d.group);
    };
    const int rank = sharedRank(decl);
    for ( int i = 0; i < kids.size(); ++i )
    {
      QgsLayerTreeNode *n = kids.at( i );
      if ( zoneOfNode( n ) != Zone::SharedFlat )
        continue;
      const auto it = declById.constFind(
          paleoIdOf( qobject_cast<QgsLayerTreeLayer *>( n )->layer() ) );
      if ( it != declById.constEnd() && sharedRank(it.value()) > rank )
      {
        *index = i;
        return;
      }
    }
    *index = kids.size();
    return;
  }

  // HorizonGroup：目标父组 = 该层位的占位/实组。
  QgsLayerTreeGroup *grp = horizonGroup( decl.horizon, decls );
  if ( !grp )
    return;
  *parent = grp;
  const int rank = groupRank( decl.group );
  QList<QgsLayerTreeNode *> members = grp->children();
  members.removeAll( const_cast<QgsLayerTreeLayer *>( self ) );
  for ( int i = 0; i < members.size(); ++i )
  {
    auto *ln = qobject_cast<QgsLayerTreeLayer *>( members.at( i ) );
    if ( !ln )
      continue; // 组内子组（用户拖入）不参与秩位
    const auto it = declById.constFind( paleoIdOf( ln->layer() ) );
    if ( it == declById.constEnd() )
      continue;
    if ( groupRank( it.value().group ) > rank )
    {
      *index = i;
      return;
    }
  }
  *index = members.size();
}

QgsLayerTreeGroup *QgisLayerOrganizer::horizonGroup( const QString &horizon,
                                                     const QVector<LayerDeclaration> &decls )
{
  QgsProject *proj = organizerProject( m_projectSvc );
  QgsLayerTree *root = proj ? proj->layerTreeRoot() : nullptr;
  if ( !root || horizon.isEmpty() )
    return nullptr;

  // 绑定凭据是 paleoHorizon 属性（用户改组名不丢）；无属性的同名组不收养
  // ——与用户自建组井水不犯河水，不抢命名。
  const QList<QgsLayerTreeNode *> kids = root->children();
  for ( QgsLayerTreeNode *n : kids )
    if ( groupHorizon( n ) == horizon )
      return qobject_cast<QgsLayerTreeGroup *>( n );

  auto *grp = new QgsLayerTreeGroup( horizon );
  grp->setCustomProperty( kHorizonProp, horizon );

  // 插入位：SharedData 区之后，按层位序插进层位组带；撞上 SharedFlat
  // 受管层即收。Unmanaged 跳过——手动层不被挤位。
  // 声明集由调用方一次取表传入（declared() 是 sqlite 全表读，逐层逐子
  // 节点复读会把建组放大成 O(层数×声明数) 次查询，goal7 W3 探针实测）。
  const int order = horizonOrder( horizon );
  QSet<QString> sharedIds;
  QSet<QString> declaredIds;
  sharedIds.reserve( decls.size() );
  declaredIds.reserve( decls.size() );
  for ( const LayerDeclaration &d : decls )
  {
    declaredIds.insert( d.layerId );
    const Zone z = zoneFor( d.horizon, d.group );
    if ( z == Zone::SharedData || z == Zone::SharedOverlay )
      sharedIds.insert( d.layerId );
  }

  int insertAt = kids.size();
  for ( int i = 0; i < kids.size(); ++i )
  {
    QgsLayerTreeNode *n = kids.at( i );
    if ( isHorizonGroup( n ) )
    {
      const QString other = groupHorizon( n );
      const int otherOrder = horizonOrder( other );
      if ( otherOrder > order
           || ( otherOrder == order && other.localeAwareCompare( horizon ) > 0 ) )
      {
        insertAt = i;
        break;
      }
      continue;
    }
    auto *ln = qobject_cast<QgsLayerTreeLayer *>( n );
    if ( ln && sharedIds.contains( paleoIdOf( ln->layer() ) ) )
      continue;
    if ( ln )
    {
      // 有声明但非置顶共享 = SharedFlat 受管层 → 组带不越过它；无声明的
      // Unmanaged 直接跳过（手动层不参与区界）。
      if ( declaredIds.contains( paleoIdOf( ln->layer() ) ) )
      {
        insertAt = i;
        break;
      }
      continue;
    }
    // 组节点（无 paleoHorizon 的用户自建组）/ 空层节点：Unmanaged——
    // 透明跳过，不挤位。
    continue;
  }
  root->insertChildNode( insertAt, grp );
  grp->setItemVisibilityChecked( true ); // 新组默认勾选——不遮挡后到的子层
  return grp;
}

// ---- 全量规整 / 剪枝 ----

void QgisLayerOrganizer::reorganize()
{
  QgsProject *proj = organizerProject( m_projectSvc );
  if ( !proj || !proj->layerTreeRoot() || !m_layerSvc )
    return;
  // 声明表一次取好贯穿三步（建组/归位/剪枝）——三处各自 declared() 会把
  // 一次规整放大成三次 sqlite 全表读（opt-05；placeLayer 单事件路径仍可
  // 现场取表，见签名默认值）。
  const QVector<LayerDeclaration> decls = m_layerSvc->declared();
  ensureHorizonGroups( &decls );
  // 按声明序逐个归位：同秩稳定，收敛于声明序而非散乱现状。
  for ( const LayerDeclaration &d : decls )
    if ( QgsMapLayer *layer = m_layerSvc->layer( d.layerId ) )
      placeLayer( layer, &decls );
  pruneVacantGroups( &decls );

  // 自定义绘制顺序生效时画布完全忽略树序。它只在「显示预测点位」时
  // 被启用（置顶图件层），此后实例化的产层会落到表尾——底图之下，
  // 整层不可见。树序即真相：把自定义序镜像回归位后的树，重开
  // 工程/批量重灌后自愈保存过的坏序。
  QgsLayerTree *root = proj->layerTreeRoot();
  if ( root->hasCustomLayerOrder() )
  {
    root->setHasCustomLayerOrder( false );
    const QList<QgsMapLayer *> order = root->layerOrder();
    root->setHasCustomLayerOrder( true );
    root->setCustomLayerOrder( order );
  }
}

void QgisLayerOrganizer::ensureHorizonGroups( const QVector<LayerDeclaration> *decls )
{
  QgsProject *proj = organizerProject( m_projectSvc );
  if ( !proj || !proj->layerTreeRoot() || !m_layerSvc )
    return;
  const QVector<LayerDeclaration> owned = decls ? QVector<LayerDeclaration>()
                                                : m_layerSvc->declared();
  const QVector<LayerDeclaration> &all = decls ? *decls : owned;
  for ( const LayerDeclaration &d : all )
    if ( !d.horizon.isEmpty() )
      horizonGroup( d.horizon, all ); // find-or-create：已存在的零开销
}

void QgisLayerOrganizer::pruneVacantGroups( const QVector<LayerDeclaration> *decls )
{
  QgsProject *proj = organizerProject( m_projectSvc );
  QgsLayerTree *root = proj ? proj->layerTreeRoot() : nullptr;
  if ( !root || !m_layerSvc )
    return;

  const QVector<LayerDeclaration> owned = decls ? QVector<LayerDeclaration>()
                                                : m_layerSvc->declared();
  const QVector<LayerDeclaration> &all = decls ? *decls : owned;
  QSet<QString> declaredHorizons;
  for ( const LayerDeclaration &d : all )
    if ( !d.horizon.isEmpty() )
      declaredHorizons.insert( d.horizon );

  const QList<QgsLayerTreeNode *> kids = root->children();
  for ( QgsLayerTreeNode *n : kids )
  {
    if ( !isHorizonGroup( n ) )
      continue;
    auto *grp = qobject_cast<QgsLayerTreeGroup *>( n );
    // 有声明 → 占位组留名；无声明且无子节点 → 剪掉。
    if ( grp->children().isEmpty()
         && !declaredHorizons.contains( groupHorizon( grp ) ) )
      root->removeChildNode( grp );
  }
}
