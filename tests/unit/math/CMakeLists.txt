# Unit tests for loki_core (math).
# Uses loki_add_test_exe() defined in tests/CMakeLists.txt.

loki_add_test_exe(
    NAME    test_math
    SOURCES test_math.cpp
    LIBS    loki_core
)

loki_add_test_exe(
    NAME    test_graph
    SOURCES test_graph.cpp
    LIBS    loki_core
)

loki_add_test_exe(
    NAME    test_scatterSurface
    SOURCES test_scatterSurface.cpp
    LIBS    loki_core
)

loki_add_test_exe(
    NAME    test_errorEllipse
    SOURCES test_errorEllipse.cpp
    LIBS    loki_core
)
