# P4c：paleo_services_well —— 测井/曲线/岩相/井簇服务生产 STATIC 切分。

add_library(paleo_services_well STATIC)

target_sources(paleo_services_well PRIVATE
  src/services/areawellchart.cpp
  src/services/areawellmetadata.cpp
  src/services/curveexpressioncapabilityspec.cpp
  src/services/curveexpressioncompiler.cpp
  src/services/curveexpressioncontract.cpp
  src/services/curveexpressioninputs.cpp
  src/services/curveexpressionplan.cpp
  src/services/curveexpressionread.cpp
  src/services/curveexpressionresult.cpp
  src/services/curveexpressionsnapshot.cpp
  src/services/petrophysatomcontract.cpp
  src/services/petrophysatominputs.cpp
  src/services/petrophysatomplan.cpp
  src/services/petrophysatomresult.cpp
  src/services/petrophyscapabilityspec.cpp
  src/services/petrophyscomputeservice.cpp
  src/services/petrophyscomputeservice_registration.cpp
  src/services/sectionwellgeometry.cpp
  src/services/wellclustercapabilityspec.cpp
  src/services/wellclustercontract.cpp
  src/services/wellclusterinputs.cpp
  src/services/wellclustermodel.cpp
  src/services/wellclusterplan.cpp
  src/services/wellclusterresult.cpp
  src/services/wellfaciesinputinspection.cpp
  src/services/wellfaciesinputplan.cpp
  src/services/wellfaciesinputplan_refs.cpp
  src/services/wellfaciesinputstore.cpp
  src/services/welllogset.cpp
  src/services/wellpathpositions.cpp
  src/services/wellpredictioninput.cpp
  src/services/wellreadiness.cpp
  src/services/wellsectioncorrelation.cpp
  src/services/welltracksource.cpp
)

target_sources(paleo_services_well PRIVATE
  src/services/areawellchart.h
  src/services/areawellmetadata.h
  src/services/curveexpressioncapabilityspec.h
  src/services/curveexpressioncompiler.h
  src/services/curveexpressioncontract.h
  src/services/curveexpressioninputs.h
  src/services/curveexpressionresult.h
  src/services/curveexpressionsnapshot.h
  src/services/petrophysatomcontract.h
  src/services/petrophysatominputs.h
  src/services/petrophysatomresult.h
  src/services/petrophyscapabilityspec.h
  src/services/petrophyscomputeservice.h
  src/services/sectionwellgeometry.h
  src/services/wellclustercapabilityspec.h
  src/services/wellclustercontract.h
  src/services/wellclusterinputs.h
  src/services/wellclustermodel.h
  src/services/wellclusterresult.h
  src/services/wellfaciesinputplan.h
  src/services/wellfaciesinputstore.h
  src/services/welllogset.h
  src/services/wellpathpositions.h
  src/services/wellpredictioninput.h
  src/services/wellreadiness.h
  src/services/wellsectioncorrelation.h
  src/services/welltracksource.h
)


# P4b：巨库吸干
target_sources(paleo_services_well PRIVATE
  src/services/faciesclassificationservice.cpp
  src/services/faciesdisplaysettings.cpp
  src/services/faciestraining.cpp
  src/services/sandratiofromlogs.cpp
)
target_sources(paleo_services_well PRIVATE
  src/services/faciesclassificationservice.h
  src/services/faciesdisplaysettings.h
  src/services/faciestraining.h
  src/services/sandratiofromlogs.h
)
target_include_directories(paleo_services_well PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_services_well
  PUBLIC
    paleo_services_toolresults
    paleo_services_core
    paleo_services_runtime
    paleo_io
    paleo_store
    paleo_domain
    paleo_algorithms
    Qt6::Core
)

target_link_libraries(paleo_services INTERFACE paleo_services_well)

