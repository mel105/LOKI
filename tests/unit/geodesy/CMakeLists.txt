# Unit tests for loki_geodesy.
# Uses loki_add_test_exe() defined in tests/CMakeLists.txt.

loki_add_test_exe(
    NAME    test_coordTransform
    SOURCES test_coordTransform.cpp
    LIBS    loki_geodesy loki_core
)

loki_add_test_exe(
    NAME    test_geodesicLine
    SOURCES test_geodesicLine.cpp
    LIBS    loki_geodesy loki_core
)

loki_add_test_exe(
    NAME    test_transform
    SOURCES test_transform.cpp
    LIBS    loki_geodesy loki_core
)

loki_add_test_exe(
    NAME    test_referenceFrame
    SOURCES test_referenceFrame.cpp
    LIBS    loki_geodesy loki_core
)

loki_add_test_exe(
    NAME    test_sjtsk
    SOURCES test_sjtsk.cpp
    LIBS    loki_geodesy loki_core
)

loki_add_test_exe(
    NAME    test_mapProjection
    SOURCES test_mapProjection.cpp
    LIBS    loki_geodesy loki_core
)

loki_add_test_exe(
    NAME    test_geodesyAnalyzer
    SOURCES test_geodesyAnalyzer.cpp
    LIBS    loki_geodesy loki_core
)

loki_add_test_exe(
    NAME    test_linesAndAreas
    SOURCES test_linesAndAreas.cpp
    LIBS    loki_geodesy loki_core
)

loki_add_test_exe(
    NAME    test_helmert
    SOURCES test_helmert.cpp
    LIBS    loki_geodesy loki_core
)

loki_add_test_exe(
    NAME    test_levelling
    SOURCES test_levelling.cpp
    LIBS    loki_geodesy loki_core
)

loki_add_test_exe(
    NAME    test_horizontal
    SOURCES test_horizontal.cpp
    LIBS    loki_geodesy loki_core
)

loki_add_test_exe(
    NAME    test_spatial
    SOURCES test_spatial.cpp
    LIBS    loki_geodesy loki_core
)

loki_add_test_exe(
    NAME    test_deformation
    SOURCES test_deformation.cpp
    LIBS    loki_geodesy loki_core
)

loki_add_test_exe(
    NAME    test_crust_load
    SOURCES test_crust_load.cpp
    LIBS    loki_geodesy loki_core
)

loki_add_test_exe(
    NAME    test_mining
    SOURCES test_mining.cpp
    LIBS    loki_geodesy loki_core
)

loki_add_test_exe(
    NAME    test_plates
    SOURCES test_plates.cpp
    LIBS    loki_geodesy loki_core
)

loki_add_test_exe(
    NAME    test_tides
    SOURCES test_tides.cpp
    LIBS    loki_geodesy loki_core
)

loki_add_test_exe(
    NAME    test_sky
    SOURCES test_sky.cpp
    LIBS    loki_geodesy loki_core
)

loki_add_test_exe(
    NAME    test_sun_sights
    SOURCES test_sun_sights.cpp
    LIBS    loki_geodesy loki_core
)

loki_add_test_exe(
    NAME    test_orbit
    SOURCES test_orbit.cpp
    LIBS    loki_geodesy loki_core
)

loki_add_test_exe(
    NAME    test_lagrange
    SOURCES test_lagrange.cpp
    LIBS    loki_geodesy loki_core
)
