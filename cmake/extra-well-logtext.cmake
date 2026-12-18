# Strict text and comprehensive SpreadsheetML adapters into WellLogRead.
# #1027：这些是纯格式适配器，编入可独立链接的 paleo_io_parse。
target_sources(paleo_io_parse_obj PRIVATE
  src/io/welllogtext.h
  src/io/welllogtext_internal.h
  src/io/welllogtext.cpp
  src/io/welllogtext_convert.cpp
  src/io/welllogtext_xml.cpp)
add_paleo_test(tst_welllogtext LIBS paleo_io_parse)
