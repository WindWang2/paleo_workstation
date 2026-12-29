// 层：数据
#pragma once

// PR-2.4：ExportJobPipeline —— 导出落盘的统一收口。
// 此前各 *export*.cpp 各自实现「路径校验 / 补建目录 / QSaveFile 或
// 旁写临时文件 + 改名 / 覆盖策略 / 取消与进度」，口径不一：有的先删旧件再
// 改名（覆盖失败窗口内旧成果已丢），有的不校验 write() 长度。本管线把
// 这些步骤收成一条：
//   1. 路径校验：非空、目标不是目录、父路径不是文件；
//   2. 目录创建：按需补建父目录（createParentDirectories）；
//   3. 覆盖 / 原子写：一律旁写同目录临时文件，成功后原子替换目标；
//      任一步失败（含取消）目标保持原样，不留半截文件与临时文件；
//      overwriteExisting=false 时目标已存在即拒绝；
//   4. 进度 / 取消钩子：取消在写入前后各检查一次，进度按 0 → 1 报告；
//   5. 结果报告：ExportJobResult 带稳定错误码、可读说明与写入字节数。

#include "../domain/paleoexport.h"
#include "../domain/result.h"

#include <QByteArray>
#include <QString>
#include <functional>

namespace paleo::exporting
{

enum class ExportOverwrite
{
  Replace,       // 目标已存在时原子替换
  FailIfExists,  // 目标已存在时拒绝，旧文件不动
};

struct ExportJobOptions
{
  bool createParentDirectories = true;
  ExportOverwrite overwrite = ExportOverwrite::Replace;
  std::function<bool()> cancelled;                  // 可空：返回 true 表示请求取消
  std::function<void( int done, int total )> progress; // 可空：单文件 0/1 → 1/1
};

struct ExportJobResult
{
  bool ok = false;
  bool cancelled = false;
  QString path;
  QString errorCode;  // 失败时稳定错误码（export.*），成功为空
  QString message;    // 失败时可读说明
  qint64 bytesWritten = 0;

  explicit operator bool() const { return ok; }
};

class PALEO_RUNTIME_HOST_EXPORT ExportJobPipeline
{
  public:
    /// 只做路径与覆盖策略校验，不创建目录、不写文件。
    static ExportJobResult validatePath( const QString &path, const ExportJobOptions &options = {} );

    /// 校验路径并按需补建父目录。
    static ExportJobResult prepareTarget( const QString &path, const ExportJobOptions &options = {} );

    /// 原子写出字节内容。
    static ExportJobResult writeBytes( const QString &path, const QByteArray &bytes,
                                       const ExportJobOptions &options = {} );

    /// 由调用方把成果写到管线给出的同目录临时路径（图片 / PDF / SVG 等
    /// 自带写文件 API 的场景），成功后由管线原子替换到目标路径。
    /// writer 返回 false 或抛错语义之外的失败时，目标保持原样。
    using StagedWriter = std::function<paleo::VoidResult( const QString &stagingPath )>;
    static ExportJobResult writeStaged( const QString &path, const StagedWriter &writer,
                                        const ExportJobOptions &options = {} );
};

} // namespace paleo::exporting
