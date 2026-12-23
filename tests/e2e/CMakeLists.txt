# =============================================================================
# tests/e2e/CMakeLists.txt
#
# End-to-end tests: every LOKI program is run on the synthetic sample data
# in samples/ (see samples/README.md). loki_gnss is not covered: it needs
# real RINEX/SP3/CLK products.
# =============================================================================

set(LOKI_SAMPLES_DIR "${PROJECT_SOURCE_DIR}/samples")

# loki_add_e2e(<config stem> <executable target> [<output dirs>])
# <output dirs>: OUTPUT sub-directories of which at least one must receive a
# file; default PROTOCOLS;CSV.
function(loki_add_e2e cfgName target)
    set(outDirs "PROTOCOLS;CSV")
    if(ARGC GREATER 2)
        set(outDirs "${ARGV2}")
    endif()
    add_test(
        NAME    "e2e: ${cfgName}"
        COMMAND ${CMAKE_COMMAND}
                -DEXE=$<TARGET_FILE:${target}>
                -DCONFIG=${LOKI_SAMPLES_DIR}/config/${cfgName}.json
                -DSAMPLES=${LOKI_SAMPLES_DIR}
                -DWORK=${CMAKE_CURRENT_BINARY_DIR}/work/${cfgName}
                "-DOUTPUT_DIRS=${outDirs}"
                -P ${CMAKE_CURRENT_SOURCE_DIR}/runApp.cmake)
    set_tests_properties("e2e: ${cfgName}" PROPERTIES LABELS "e2e" TIMEOUT 600)
endfunction()

# loki_add_e2e_cmd(<config stem> <command> [<output dirs>])
# Same as loki_add_e2e, but runs "loki <command> config.json".
function(loki_add_e2e_cmd cfgName cmd)
    set(outDirs "PROTOCOLS;CSV")
    if(ARGC GREATER 2)
        set(outDirs "${ARGV2}")
    endif()
    add_test(
        NAME    "e2e: loki ${cmd}"
        COMMAND ${CMAKE_COMMAND}
                -DEXE=$<TARGET_FILE:loki>
                -DCMD=${cmd}
                -DCONFIG=${LOKI_SAMPLES_DIR}/config/${cfgName}.json
                -DSAMPLES=${LOKI_SAMPLES_DIR}
                -DWORK=${CMAKE_CURRENT_BINARY_DIR}/work/loki_${cmd}
                "-DOUTPUT_DIRS=${outDirs}"
                -P ${CMAKE_CURRENT_SOURCE_DIR}/runApp.cmake)
    set_tests_properties("e2e: loki ${cmd}" PROPERTIES LABELS "e2e" TIMEOUT 600)
endfunction()

# loki (overview program) writes only the log when plots are off.
loki_add_e2e(loki_homogeneity loki LOG)
loki_add_e2e(homogenization   homogenization)
loki_add_e2e(outlier          loki_outlier_app)
loki_add_e2e(filter           loki_filter_app)
loki_add_e2e(regression       loki_regression_app)
loki_add_e2e(stationarity     loki_stationarity_app)
loki_add_e2e(arima            loki_arima_app)
loki_add_e2e(ssa              loki_ssa_app)
loki_add_e2e(decomposition    loki_decomposition_app)
loki_add_e2e(spectral         loki_spectral_app)
loki_add_e2e(kalman           loki_kalman_app)
loki_add_e2e(qc               loki_qc_app)
loki_add_e2e(clustering       loki_clustering_app)
loki_add_e2e(simulate         loki_simulate_app)
loki_add_e2e(evt              loki_evt_app)
loki_add_e2e(kriging          loki_kriging_app)
loki_add_e2e(spline           loki_spline_app)
loki_add_e2e(spatial          loki_spatial_app)
loki_add_e2e(geodesy          loki_geodesy_app)
loki_add_e2e(multivariate     loki_multivariate_app)

# The same sample runs through "loki <command>".
loki_add_e2e_cmd(homogenization   homogeneity)
loki_add_e2e_cmd(outlier          outlier)
loki_add_e2e_cmd(filter           filter)
loki_add_e2e_cmd(regression       regression)
loki_add_e2e_cmd(stationarity     stationarity)
loki_add_e2e_cmd(arima            arima)
loki_add_e2e_cmd(ssa              ssa)
loki_add_e2e_cmd(decomposition    decomposition)
loki_add_e2e_cmd(spectral         spectral)
loki_add_e2e_cmd(kalman           kalman)
loki_add_e2e_cmd(qc               qc)
loki_add_e2e_cmd(clustering       clustering)
loki_add_e2e_cmd(simulate         simulate)
loki_add_e2e_cmd(evt              evt)
loki_add_e2e_cmd(kriging          kriging)
loki_add_e2e_cmd(spline           spline)
loki_add_e2e_cmd(spatial          spatial)
loki_add_e2e_cmd(geodesy          geodesy)
loki_add_e2e_cmd(multivariate     multivariate)
