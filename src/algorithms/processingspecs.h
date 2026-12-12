// 层：数据
// algorithms/processingspecs.h — Processing 算法元数据表的 QGIS-free 读取面。
// services 的 AlgorithmSpecRegistry 读取同一表；实现工厂绑定的强类型声明在
// paleoalgorithms.h（既有 QGIS 面向头），定义仍在 processingspecs.cpp。
#pragma once

#include "../domain/algorithmspeccontract.h"

#include <QVector>

namespace paleo::processing
{

// 纯 spec 投影（拷贝），供 services 层并入全算法注册表。返回顺序是既有
// AlgorithmSpecRegistry processing 目录顺序；provider 顺序请遍历 bindings()。
QVector<AlgorithmSpec> specs();

// 静态表内 spec 的只读指针；未知 id 返回 nullptr。
const AlgorithmSpec *specFor( const QString &algorithmId );

} // namespace paleo::processing
