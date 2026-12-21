# Unit tests for loki_outlier.
# Uses loki_add_test_exe() defined in tests/CMakeLists.txt.

loki_add_test_exe(
    NAME    test_madDetector
    SOURCES test_madDetector.cpp
    LIBS    loki_outlier loki_core
)

loki_add_test_exe(
    NAME    test_zScoreDetector
    SOURCES test_zScoreDetector.cpp
    LIBS    loki_outlier loki_core
)

loki_add_test_exe(
    NAME    test_iqrDetector
    SOURCES test_iqrDetector.cpp
    LIBS    loki_outlier loki_core
)

loki_add_test_exe(
    NAME    test_outlierCleaner
    SOURCES test_outlierCleaner.cpp
    LIBS    loki_outlier loki_core
)
