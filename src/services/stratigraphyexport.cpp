// 层：数据
#include "stratigraphyexport.h"
#include "exportjobpipeline.h"
#include <QByteArray>
#include <QTextStream>
#include <algorithm>
#include <cmath>
bool exportStratigraphySeries(const paleo::data::InterpretationSeries& s,const QString& path,QString& error) {
 QByteArray bytes;QTextStream out(&bytes);out<<"axis,value,quality\n";
 for(size_t i=0;i<std::min(s.axis.size(),s.values.size());++i)
  out<<QString::number(s.axis[i],'g',17)<<','<<(std::isfinite(s.values[i])?QString::number(s.values[i],'g',17):QString())<<','<<(i<s.quality.size()?int(s.quality[i]):0)<<'\n';
 out.flush();if(out.status()!=QTextStream::Ok){error=QStringLiteral("写入失败");return false;}
 // PR-2.4：落盘经 ExportJobPipeline（原子替换目标；沿用旧口径不补建父目录）。
 paleo::exporting::ExportJobOptions options;options.createParentDirectories=false;
 const paleo::exporting::ExportJobResult result=paleo::exporting::ExportJobPipeline::writeBytes(path,bytes,options);
 if(!result.ok){error=result.message;return false;}
 return true;
}
