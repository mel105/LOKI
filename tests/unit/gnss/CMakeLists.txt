# Unit tests for loki_gnss.
# Uses loki_add_test_exe() defined in tests/CMakeLists.txt.

loki_add_test_exe(
    NAME    test_gnssCorrections
    SOURCES test_gnssCorrections.cpp
    LIBS    loki_gnss loki_geodesy loki_core
)
target_compile_definitions(test_gnssCorrections PRIVATE
    LOKI_SAMPLES_INPUT="${PROJECT_SOURCE_DIR}/samples/INPUT/")

loki_add_test_exe(
    NAME    test_keplerOrbit
    SOURCES test_keplerOrbit.cpp
    LIBS    loki_gnss loki_core
)

loki_add_test_exe(
    NAME    test_rinexNavParser
    SOURCES test_rinexNavParser.cpp
    LIBS    loki_gnss loki_core
)

loki_add_test_exe(
    NAME    test_gnssProductParsers
    SOURCES test_gnssProductParsers.cpp
    LIBS    loki_gnss loki_core
)

loki_add_test_exe(
    NAME    test_gnssDownloader
    SOURCES test_gnssDownloader.cpp
    LIBS    loki_gnss loki_core
)

loki_add_test_exe(
    NAME    test_solidTides
    SOURCES test_solidTides.cpp
    LIBS    loki_gnss loki_core
)

loki_add_test_exe(
    NAME    test_kinematicPpp
    SOURCES test_kinematicPpp.cpp
    LIBS    loki_gnss loki_geodesy loki_core
)

loki_add_test_exe(
    NAME    test_obsQuality
    SOURCES test_obsQuality.cpp
    LIBS    loki_gnss loki_core
)

loki_add_test_exe(
    NAME    test_productQuality
    SOURCES test_productQuality.cpp
    LIBS    loki_gnss loki_geodesy loki_core
)
target_compile_definitions(test_productQuality PRIVATE
    LOKI_SAMPLES_INPUT="${PROJECT_SOURCE_DIR}/samples/INPUT/")

loki_add_test_exe(
    NAME    test_troposphere
    SOURCES test_troposphere.cpp
    LIBS    loki_gnss loki_geodesy loki_core
)
target_compile_definitions(test_troposphere PRIVATE
    LOKI_SAMPLES_INPUT="${PROJECT_SOURCE_DIR}/samples/INPUT/")

loki_add_test_exe(
    NAME    test_weatherModel
    SOURCES test_weatherModel.cpp
    LIBS    loki_gnss loki_core
)

loki_add_test_exe(
    NAME    test_tropoCombiner
    SOURCES test_tropoCombiner.cpp
    LIBS    loki_gnss loki_core
)
target_compile_definitions(test_tropoCombiner PRIVATE
    LOKI_SAMPLES_INPUT="${PROJECT_SOURCE_DIR}/samples/INPUT/")

loki_add_test_exe(
    NAME    test_stationTec
    SOURCES test_stationTec.cpp
    LIBS    loki_gnss loki_core
)
target_compile_definitions(test_stationTec PRIVATE
    LOKI_SAMPLES_INPUT="${PROJECT_SOURCE_DIR}/samples/INPUT/")

loki_add_test_exe(
    NAME    test_tecMapper
    SOURCES test_tecMapper.cpp
    LIBS    loki_gnss loki_core
)

# The download from the Climate Data Store against a server on this computer.
find_package(CURL QUIET)
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND AND CURL_FOUND)
    add_test(NAME "Climate Data Store: download"
             COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/cds_server.py $<TARGET_FILE:test_weatherModel>)
endif()
