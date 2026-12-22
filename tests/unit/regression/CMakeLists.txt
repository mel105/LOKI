# Unit tests for loki_regression.
# Uses loki_add_test_exe() defined in tests/CMakeLists.txt.

loki_add_test_exe(
    NAME    test_linearRegressor
    SOURCES test_linearRegressor.cpp
    LIBS    loki_regression loki_core
)

loki_add_test_exe(
    NAME    test_polynomialRegressor
    SOURCES test_polynomialRegressor.cpp
    LIBS    loki_regression loki_core
)

loki_add_test_exe(
    NAME    test_harmonicRegressor
    SOURCES test_harmonicRegressor.cpp
    LIBS    loki_regression loki_core
)

loki_add_test_exe(
    NAME    test_robustRegressor
    SOURCES test_robustRegressor.cpp
    LIBS    loki_regression loki_core
)
