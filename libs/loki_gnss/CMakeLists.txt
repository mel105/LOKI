cmake_minimum_required(VERSION 3.25)

add_library(loki_gnss STATIC
    src/gnssConfigLoader.cpp
    src/rinexNavParser.cpp
    src/rinexObsParser.cpp
    src/keplerOrbit.cpp
    src/satVisibility.cpp
    src/sppSolver.cpp
    src/broadcastOrbit.cpp
    src/gnssUtils.cpp
    src/gzipReader.cpp
    src/ionosphere.cpp
    src/troposphere.cpp
    src/relativity.cpp
    src/gnssAnalyzer.cpp
    src/gnssProtocol.cpp
    src/gnssCsvExport.cpp
    src/plotGnss.cpp
    src/solidTides.cpp
    # PPP additions
    src/sp3Parser.cpp
    src/clkParser.cpp
    src/antexParser.cpp
    src/sp3Orbit.cpp
    src/phaseWindup.cpp
    src/pppFilter.cpp
    src/pppSolver.cpp
    src/obsBiasParser.cpp
    # Product download (loki_gnss --download)
    src/gnssProductCatalog.cpp
    src/sessionMerge.cpp
    src/gnssDownloader.cpp
    src/gnssSession.cpp
    # Quality of the input files (loki_gnss_qc)
    src/gnssQcConfigLoader.cpp
    src/signalBands.cpp
    src/obsQuality.cpp
    src/seriesCheck.cpp
    src/orbitQuality.cpp
    src/clockQuality.cpp
    src/broadcastQuality.cpp
    src/gnssQcAnalyzer.cpp
    src/gnssQcReport.cpp
    src/gnssQcProducts.cpp
    # Troposphere (loki_tropo)
    src/gpt3.cpp
    src/troposphereFile.cpp
    src/meteoSeries.cpp
    src/csvRows.cpp
    src/weatherProfile.cpp
    src/gribReader.cpp
    src/weatherGrid.cpp
    src/tropoCombiner.cpp
    src/combineAnalyzer.cpp
    src/zipReader.cpp
    src/cdsClient.cpp
    src/tropoConfigLoader.cpp
    src/tropoAnalyzer.cpp
    src/tropoReport.cpp
    # Ionosphere (loki_iono)
    src/ionexFile.cpp
    src/stationTec.cpp
    src/tecMapper.cpp
    src/tecMapAnalyzer.cpp
    src/ionoConfigLoader.cpp
    src/ionoAnalyzer.cpp
    src/ionoReport.cpp
)

target_include_directories(loki_gnss
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

find_package(Threads REQUIRED)
target_link_libraries(loki_gnss
    PUBLIC
        loki_core
        loki_geodesy
    PRIVATE
        loki_spatial
        -lz
        Threads::Threads
)

# libcurl is optional: without it loki_gnss builds, but --download reports
# that the program was built without download support.
find_package(CURL QUIET)
if(CURL_FOUND)
    target_link_libraries(loki_gnss PRIVATE CURL::libcurl)
    target_compile_definitions(loki_gnss PRIVATE LOKI_GNSS_HAVE_CURL)
    message(STATUS "loki_gnss: libcurl ${CURL_VERSION_STRING} found -- download enabled")
else()
    message(WARNING "loki_gnss: libcurl not found -- 'loki_gnss --download' disabled. "
                    "MSYS2: pacman -S mingw-w64-ucrt-x86_64-curl")
endif()

target_include_directories(loki_gnss SYSTEM PUBLIC
    $<TARGET_PROPERTY:Eigen3::Eigen,INTERFACE_INCLUDE_DIRECTORIES>)

target_compile_features(loki_gnss PRIVATE cxx_std_20)

# Lets the GNSS programs find tools/hatanaka/CRX2RNX in the source tree when the
# configured path and the workspace copy are missing.
set_source_files_properties(src/gnssSession.cpp PROPERTIES
    COMPILE_DEFINITIONS LOKI_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
