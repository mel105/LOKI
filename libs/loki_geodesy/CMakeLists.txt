cmake_minimum_required(VERSION 3.25)

add_library(loki_geodesy STATIC
    src/geodesyJson.cpp
    src/geodesyConfigLoader.cpp
    src/transformConfigLoader.cpp
    src/coordTransform.cpp
    src/mapProjection.cpp
    src/referenceFrame.cpp
    src/geodeticGrid.cpp
    src/sjtsk.cpp
    src/coordConverter.cpp
    src/helmertEstimation.cpp
    src/helmertConfigLoader.cpp
    src/helmertAnalyzer.cpp
    src/helmertReport.cpp
    src/levellingAdjustment.cpp
    src/networkTests.cpp
    src/horizontalAdjustment.cpp
    src/horizontalAnalyzer.cpp
    src/horizontalReport.cpp
    src/spatialAdjustment.cpp
    src/spatialFrame.cpp
    src/spatialAnalyzer.cpp
    src/spatialReport.cpp
    src/networkConfigLoader.cpp
    src/networkLoader.cpp
    src/networkAnalyzer.cpp
    src/networkReport.cpp
    src/textTable.cpp
    src/epochComparison.cpp
    src/strain.cpp
    src/earthModel.cpp
    src/loadLove.cpp
    src/loadGreen.cpp
    src/areaTable.cpp
    src/miningSubsidence.cpp
    src/miningLoader.cpp
    src/miningAnalyzer.cpp
    src/miningReport.cpp
    src/plateMotion.cpp
    src/plateLoader.cpp
    src/plateAnalyzer.cpp
    src/plateReport.cpp
    src/solidTide.cpp
    src/oceanTide.cpp
    src/tideLoader.cpp
    src/tideAnalyzer.cpp
    src/tideReport.cpp
    src/crustLoad.cpp
    src/crustLoadLoader.cpp
    src/crustLoadAnalyzer.cpp
    src/crustLoadReport.cpp
    src/deformationConfigLoader.cpp
    src/deformationLoader.cpp
    src/deformationAnalyzer.cpp
    src/deformationReport.cpp
    src/skyTime.cpp
    src/timeZone.cpp
    src/refraction.cpp
    src/sunPosition.cpp
    src/sunDay.cpp
    src/sunSights.cpp
    src/orbitElements.cpp
    src/gravityField.cpp
    src/earthOrientation.cpp
    src/twoLineElements.cpp
    src/satelliteOrbit.cpp
    src/lagrangeOrbit.cpp
    src/satellitePass.cpp
    src/orbitConfigLoader.cpp
    src/orbitFit.cpp
    src/orbitLoader.cpp
    src/orbitAnalyzer.cpp
    src/orbitReport.cpp
    src/skyConfigLoader.cpp
    src/skyLoader.cpp
    src/skyAnalyzer.cpp
    src/skyReport.cpp
    src/skySightsReport.cpp
    src/propagationCheck.cpp
    src/transformAnalyzer.cpp
    src/geodesicLine.cpp
    src/geodesicAccuracy.cpp
    src/loxodrome.cpp
    src/geodesicPolygon.cpp
    src/geodesyAnalyzer.cpp
    src/geodesyReport.cpp
    src/plotGeodesy.cpp
)

target_include_directories(loki_geodesy
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

target_link_libraries(loki_geodesy
    PUBLIC
        loki_core
    PRIVATE
        geodesic         # GeographicLib
        erfa             # time scales, position of the Sun
        sgp4             # satellites from two-line elements
        -lz              # compressed grids
)

# The official grids are in data/grids, see cmake/GeodeticGrids.cmake.
target_compile_definitions(loki_geodesy PRIVATE LOKI_SOURCE_DIR="${PROJECT_SOURCE_DIR}")

target_include_directories(loki_geodesy SYSTEM PUBLIC
    $<TARGET_PROPERTY:Eigen3::Eigen,INTERFACE_INCLUDE_DIRECTORIES>)

target_compile_features(loki_geodesy PRIVATE cxx_std_20)
