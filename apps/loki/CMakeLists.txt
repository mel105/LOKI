cmake_minimum_required(VERSION 3.25)

# ─────────────────────────────────────────────────────────────────────────────
# loki — command-line application
# ─────────────────────────────────────────────────────────────────────────────

add_executable(loki
    main.cpp
)

target_link_libraries(loki
    PRIVATE loki::app
    PRIVATE loki::core
    PRIVATE loki::homogeneity
    PRIVATE loki_compiler_options
    PRIVATE loki_arima_app_cmd
    PRIVATE loki_clustering_app_cmd
    PRIVATE loki_decomposition_app_cmd
    PRIVATE loki_evt_app_cmd
    PRIVATE loki_filter_app_cmd
    PRIVATE loki_geodesy_app_cmd
    PRIVATE loki_gnss_app_cmd
    PRIVATE loki_gnss_qc_app_cmd
    PRIVATE loki_helmert_app_cmd
    PRIVATE homogenization_cmd
    PRIVATE loki_kalman_app_cmd
    PRIVATE loki_kriging_app_cmd
    PRIVATE loki_multivariate_app_cmd
    PRIVATE loki_network_app_cmd
    PRIVATE loki_deformation_app_cmd
    PRIVATE loki_sky_app_cmd
    PRIVATE loki_orbit_app_cmd
    PRIVATE loki_outlier_app_cmd
    PRIVATE loki_qc_app_cmd
    PRIVATE loki_regression_app_cmd
    PRIVATE loki_simulate_app_cmd
    PRIVATE loki_spatial_app_cmd
    PRIVATE loki_spectral_app_cmd
    PRIVATE loki_spline_app_cmd
    PRIVATE loki_ssa_app_cmd
    PRIVATE loki_stationarity_app_cmd
    PRIVATE loki_transform_app_cmd
    PRIVATE loki_tropo_app_cmd
    PRIVATE loki_iono_app_cmd
)

install(TARGETS loki RUNTIME DESTINATION bin)
