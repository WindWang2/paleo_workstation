// 层：数据
// io 角色：解析
#pragma once
#include "outsourceworkbook.h"
#include "welltabletypes.h"

namespace paleo::io {
inline constexpr char sectionTopsProfile[] = "paleo_section_tops_v1";
WorkbookReadResult readSectionTopsCsv(const QString &text, int rowLimit, bool *limited);
WellTable sectionTopsTable(const WorkbookReadResult &workbook);
}
