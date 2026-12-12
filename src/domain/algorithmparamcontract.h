// 层：数据
// domain/algorithmparamcontract.h — 算法标量参数契约类型。
// services/algoparamschema.h 继续作为 UI 注册表门面并 re-export 本头；
// 契约本身放在 domain，供 algorithms 与 services 同向消费（#986 无依赖环）。
#pragma once

#include <QString>
#include <QVariant>
#include <QVector>

// InList 选项：label 为用户可见词，value 为传给算法的值（页面用 userData）。
struct AlgorithmParamOption
{
  QString label;
  QVariant value;
};

struct AlgorithmParamField
{
  enum Type
  {
    Int,       // QSpinBox → int
    Double,    // QDoubleSpinBox → double
    String,    // QLineEdit → QString
    FloatList, // QLineEdit 逗号分隔 → QVariantList(float)
    InList,    // QComboBox 词表 → userData
    StringList // 字符串数组；options 非空时每一项必须命中词表
  };

  // false：缺省时不把 defaultValue 写进执行参数（例如 FACIES_CODE 缺席表示不写元数据）。
  bool applyDefaultWhenAbsent = true;

  QString key;   // Processing 参数名（如 "PASSES"），params map 的键
  QString label; // 用户可见标签（tr 由实现侧承载）
  Type type = Double;
  QVariant defaultValue;
  bool required = false; // String 非空必填（收集侧拒收并写状态；主线7）
  bool hasMin = false;
  double minValue = 0.0;
  bool hasMax = false;
  double maxValue = 0.0;
  int decimals = 2;               // Double 显示小数位
  QString suffix;                 // 单位后缀（如 "°"），可空
  QVector<AlgorithmParamOption> options; // InList 词表（其余类型为空）

  // Processing 投影提示（首批 spec-driven 算法使用；空值按 type 推导）。
  // 这些字段只描述 QgsProcessingParameter 的构造事实，UI/校验语义仍以上述
  // 通用字段为准。
  QString processingType;            // field | boolean | enum | number | string；空 = 按 type 推导
  QString processingLabel;           // 空 = 使用 label
  QString processingParentParameter; // processingType=field 时的父图层参数
  QString processingFieldDataType;   // any | numeric | string；空 = any
  bool processingOptional = false;
  bool processingMultiLine = false;
  // Processing 构造事实需要能与 UI/agent schema 的通用默认值分开：例如
  // schema 可把 FIELD 的推荐列名记为 "z"，而 QgsProcessingParameterField
  // 的历史构造仍是空默认值。hasProcessingDefaultValue=false 时投影沿用
  // defaultValue；true 时使用 processingDefaultValue（哪怕它本身 invalid）。
  bool hasProcessingDefaultValue = false;
  QVariant processingDefaultValue;
  // Processing 数值上下界同样按历史 initAlgorithm 构造事实显式登记；
  // 不与 UI/schema 的 hasMin/hasMax 互相隐式推断。
  bool processingHasMin = false;
  double processingMinValue = 0.0;
  bool processingHasMax = false;
  double processingMaxValue = 0.0;
};
