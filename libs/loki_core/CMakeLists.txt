cmake_minimum_required(VERSION 3.25)

add_library(loki_core STATIC)

target_sources(loki_core
    PRIVATE
        src/core/logger.cpp
        src/core/configLoader.cpp
        src/core/directoryScanner.cpp
        src/core/duration.cpp
        src/timeseries/timeStamp.cpp
        src/timeseries/timeSeries.cpp
        src/timeseries/gapFiller.cpp
        src/timeseries/deseasonalizer.cpp
        src/timeseries/medianYearSeries.cpp
        src/io/loader.cpp
        src/io/spatialLoader.cpp
        src/io/geodesyLoader.cpp
        src/io/dataManager.cpp
        src/io/csvTable.cpp
        src/io/gnuplot.cpp
        src/io/plot.cpp
        src/stats/descriptive.cpp
        src/stats/filter.cpp
        src/stats/distributions.cpp
        src/stats/hypothesis.cpp
        src/stats/wCorrelation.cpp
        src/stats/bootstrap.cpp
        src/stats/sampling.cpp
        src/stats/permutation.cpp
        src/math/lsq.cpp
        src/math/designMatrix.cpp
        src/math/hatMatrix.cpp
        src/math/lagMatrix.cpp
        src/math/lm.cpp
        src/math/embedMatrix.cpp
        src/math/randomizedSvd.cpp
        src/math/spline.cpp
        src/math/nelderMead.cpp
        src/math/krigingVariogram.cpp
        src/math/spatialVariogram.cpp
        src/math/rbf.cpp
        src/math/scatterSurface.cpp
        src/math/naturalNeighbor.cpp 
        src/math/krigingBase.cpp
        src/math/simpleKriging.cpp
        src/math/ordinaryKriging.cpp
        src/math/universalKriging.cpp
        src/math/bspline.cpp
        src/math/bsplineFit.cpp
        src/math/interpolation.cpp
        src/math/errorEllipse.cpp
        src/math/graph.cpp
)

target_include_directories(loki_core
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<BUILD_INTERFACE:${CMAKE_BINARY_DIR}/generated>
        $<INSTALL_INTERFACE:include>
)

# Eigen and nlohmann_json are marked SYSTEM so that their headers are excluded
# from -Wall / -Werror diagnostics. LOKI source files are not affected.
target_link_libraries(loki_core
    PUBLIC  nlohmann_json::nlohmann_json
    PRIVATE loki_compiler_options
)

target_include_directories(loki_core SYSTEM
    PUBLIC
        $<TARGET_PROPERTY:Eigen3::Eigen,INTERFACE_INCLUDE_DIRECTORIES>
)

add_library(loki::core ALIAS loki_core)