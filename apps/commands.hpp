#pragma once

/**
 * @file commands.hpp
 * @brief Entry points of the LOKI programs.
 *
 * Each program in apps/<dir>/ keeps its work in command.cpp as
 * loki::cmd::<name>(argc, argv). Its own main.cpp only calls that function,
 * and the "loki" program calls it for "loki <name> ...". argv[0] is the
 * program or command name; the remaining arguments are the program's own.
 */
namespace loki::cmd {

/// @brief Program loki_arima: same arguments and outputs as the separate binary.
int arima(int argc, char* argv[]);

/// @brief Program loki_clustering: same arguments and outputs as the separate binary.
int clustering(int argc, char* argv[]);

/// @brief Program loki_decomposition: same arguments and outputs as the separate binary.
int decomposition(int argc, char* argv[]);

/// @brief Program loki_evt: same arguments and outputs as the separate binary.
int evt(int argc, char* argv[]);

/// @brief Program loki_filter: same arguments and outputs as the separate binary.
int filter(int argc, char* argv[]);

/// @brief Program loki_geodesy: same arguments and outputs as the separate binary.
int geodesy(int argc, char* argv[]);

/// @brief Program loki_gnss: same arguments and outputs as the separate binary.
int gnss(int argc, char* argv[]);

/// @brief Program loki_helmert: same arguments and outputs as the separate binary.
int helmert(int argc, char* argv[]);

/// @brief Program homogenization: same arguments and outputs as the separate binary.
int homogeneity(int argc, char* argv[]);

/// @brief Program loki_kalman: same arguments and outputs as the separate binary.
int kalman(int argc, char* argv[]);

/// @brief Program loki_kriging: same arguments and outputs as the separate binary.
int kriging(int argc, char* argv[]);

/// @brief Program loki_multivariate: same arguments and outputs as the separate binary.
int multivariate(int argc, char* argv[]);

/// @brief Program loki_network: same arguments and outputs as the separate binary.
int network(int argc, char* argv[]);

/// @brief Program loki_deformation: same arguments and outputs as the separate binary.
int deformation(int argc, char* argv[]);

/// @brief Program loki_sky: same arguments and outputs as the separate binary.
int sky(int argc, char* argv[]);

/// @brief Program loki_gnss_qc: same arguments and outputs as the separate binary.
int gnssQc(int argc, char* argv[]);

/// @brief Program loki_tropo: same arguments and outputs as the separate binary.
int tropo(int argc, char* argv[]);

/// @brief Program loki_iono: same arguments and outputs as the separate binary.
int iono(int argc, char* argv[]);

/// @brief Program loki_orbit: same arguments and outputs as the separate binary.
int orbit(int argc, char* argv[]);

/// @brief Program loki_outlier: same arguments and outputs as the separate binary.
int outlier(int argc, char* argv[]);

/// @brief Program loki_qc: same arguments and outputs as the separate binary.
int qc(int argc, char* argv[]);

/// @brief Program loki_regression: same arguments and outputs as the separate binary.
int regression(int argc, char* argv[]);

/// @brief Program loki_simulate: same arguments and outputs as the separate binary.
int simulate(int argc, char* argv[]);

/// @brief Program loki_spatial: same arguments and outputs as the separate binary.
int spatial(int argc, char* argv[]);

/// @brief Program loki_spectral: same arguments and outputs as the separate binary.
int spectral(int argc, char* argv[]);

/// @brief Program loki_spline: same arguments and outputs as the separate binary.
int spline(int argc, char* argv[]);

/// @brief Program loki_ssa: same arguments and outputs as the separate binary.
int ssa(int argc, char* argv[]);

/// @brief Program loki_stationarity: same arguments and outputs as the separate binary.
int stationarity(int argc, char* argv[]);

/// @brief Program loki_transform: same arguments and outputs as the separate binary.
int transform(int argc, char* argv[]);

} // namespace loki::cmd
