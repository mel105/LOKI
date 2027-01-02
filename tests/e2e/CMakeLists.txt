# =============================================================================
# tests/e2e/CMakeLists.txt
#
# End-to-end tests: every LOKI program is run on the synthetic sample data
# in samples/ (see samples/README.md). The PPP of loki_gnss is not covered: it
# needs real SP3/CLK products.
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

# loki_add_e2e_nognuplot(<config stem> <command>)
# Runs "loki <command> config.json" with the plots of the sample config on and
# gnuplot missing: the program must skip the plots and still write its output.
function(loki_add_e2e_nognuplot cfgName cmd)
    add_test(
        NAME    "e2e: loki ${cmd} without gnuplot"
        COMMAND ${CMAKE_COMMAND}
                -DEXE=$<TARGET_FILE:loki>
                -DCMD=${cmd}
                -DNO_GNUPLOT=ON
                -DCONFIG=${LOKI_SAMPLES_DIR}/config/${cfgName}.json
                -DSAMPLES=${LOKI_SAMPLES_DIR}
                -DWORK=${CMAKE_CURRENT_BINARY_DIR}/work/nognuplot_${cmd}
                "-DOUTPUT_DIRS=PROTOCOLS;CSV"
                -P ${CMAKE_CURRENT_SOURCE_DIR}/runApp.cmake)
    set_tests_properties("e2e: loki ${cmd} without gnuplot"
                         PROPERTIES LABELS "e2e" TIMEOUT 600)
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
loki_add_e2e(geodesy_direct   loki_geodesy_app)
loki_add_e2e(geodesy_line     loki_geodesy_app)
loki_add_e2e(geodesy_polygon  loki_geodesy_app)
loki_add_e2e(transform        loki_transform_app)
loki_add_e2e(helmert          loki_helmert_app)
loki_add_e2e(helmert_2d       loki_helmert_app)
loki_add_e2e(network          loki_network_app)
loki_add_e2e(network_horizontal loki_network_app)
loki_add_e2e(network_spatial  loki_network_app)
loki_add_e2e(network_plan     loki_network_app)
loki_add_e2e(deformation      loki_deformation_app)
loki_add_e2e(deformation_load loki_deformation_app)
loki_add_e2e(deformation_mining loki_deformation_app)
loki_add_e2e(deformation_plate loki_deformation_app)
loki_add_e2e(deformation_tide loki_deformation_app)
loki_add_e2e(sky              loki_sky_app)
loki_add_e2e(sky_sun          loki_sky_app)
loki_add_e2e(sky_time         loki_sky_app)
loki_add_e2e(sky_azimuth      loki_sky_app)
loki_add_e2e(sky_position     loki_sky_app)
loki_add_e2e(orbit            loki_orbit_app)
loki_add_e2e(orbit_passes     loki_orbit_app)
loki_add_e2e(orbit_numerical  loki_orbit_app)
loki_add_e2e(orbit_elements   loki_orbit_app)
loki_add_e2e(orbit_fit        loki_orbit_app)
loki_add_e2e(orbit_lagrange   loki_orbit_app)
loki_add_e2e(gnss_qc          loki_gnss_qc_app)
loki_add_e2e(gnss_qc_products loki_gnss_qc_app)
loki_add_e2e(gnss_spp         loki_gnss_app)
loki_add_e2e(tropo            loki_tropo_app)
loki_add_e2e(tropo_combine    loki_tropo_app)
loki_add_e2e(iono             loki_iono_app)
loki_add_e2e(iono_map         loki_iono_app)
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
loki_add_e2e_cmd(transform        transform)
loki_add_e2e_cmd(helmert          helmert)
loki_add_e2e_cmd(network          network)
loki_add_e2e_cmd(deformation      deformation)
loki_add_e2e_cmd(sky              sky)
loki_add_e2e_cmd(orbit            orbit)
loki_add_e2e_cmd(gnss_qc          gnss_qc)
loki_add_e2e_cmd(gnss_spp         gnss)
loki_add_e2e_cmd(tropo            tropo)
loki_add_e2e_cmd(iono             iono)
loki_add_e2e_cmd(multivariate     multivariate)

# The same samples with plots on and gnuplot missing.
loki_add_e2e_nognuplot(homogenization   homogeneity)
loki_add_e2e_nognuplot(outlier          outlier)
loki_add_e2e_nognuplot(filter           filter)
loki_add_e2e_nognuplot(regression       regression)
loki_add_e2e_nognuplot(stationarity     stationarity)
loki_add_e2e_nognuplot(arima            arima)
loki_add_e2e_nognuplot(ssa              ssa)
loki_add_e2e_nognuplot(decomposition    decomposition)
loki_add_e2e_nognuplot(spectral         spectral)
loki_add_e2e_nognuplot(kalman           kalman)
loki_add_e2e_nognuplot(qc               qc)
loki_add_e2e_nognuplot(clustering       clustering)
loki_add_e2e_nognuplot(simulate         simulate)
loki_add_e2e_nognuplot(evt              evt)
loki_add_e2e_nognuplot(kriging          kriging)
loki_add_e2e_nognuplot(spline           spline)
loki_add_e2e_nognuplot(spatial          spatial)
loki_add_e2e_nognuplot(geodesy          geodesy)
loki_add_e2e_nognuplot(multivariate     multivariate)
