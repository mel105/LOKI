# Unit tests for loki_homogeneity.
# Uses loki_add_test_exe() defined in tests/CMakeLists.txt.

loki_add_test_exe(
    NAME    test_changePointDetector
    SOURCES test_changePointDetector.cpp
    LIBS    loki_homogeneity loki_core
)

loki_add_test_exe(
    NAME    test_multiChangePointDetector
    SOURCES test_multiChangePointDetector.cpp
    LIBS    loki_homogeneity loki_core
)

loki_add_test_exe(
    NAME    test_gapFiller
    SOURCES test_gapFiller.cpp
    LIBS    loki_homogeneity loki_core
)

loki_add_test_exe(
    NAME    test_medianYearSeries
    SOURCES test_medianYearSeries.cpp
    LIBS    loki_core loki_homogeneity
)

loki_add_test_exe(
    NAME    test_deseasonalizer
    SOURCES test_deseasonalizer.cpp
    LIBS    loki_core loki_homogeneity
)

loki_add_test_exe(
    NAME    test_seriesAdjuster
    SOURCES test_seriesAdjuster.cpp
    LIBS    loki_core loki_homogeneity
)

loki_add_test_exe(
    NAME    test_homogeneityCsv
    SOURCES test_homogeneityCsv.cpp
    LIBS    loki_homogeneity loki_core
)
