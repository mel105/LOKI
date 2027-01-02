#pragma once

#include <loki/gnss/gnssConfig.hpp>
#include <loki/gnss/gnssProductCatalog.hpp>
#include <loki/gnss/gnssTypes.hpp>
#include <loki/gnss/obsBiasParser.hpp>
#include <loki/gnss/pppSolver.hpp>
#include <loki/gnss/sp3Orbit.hpp>

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace loki::gnss {

/**
 * @brief Command-line options shared by the GNSS programs.
 */
struct SessionOptions {
    bool download    {false};              ///< --download or --download-only
    bool downloadOnly{false};              ///< --download-only
    bool dryRun      {false};              ///< --dry-run
    bool bad         {false};              ///< An option was used wrongly; already reported on stderr.
    std::optional<std::string> station;    ///< --station CODE
    std::optional<std::string> date;       ///< --date YYYY-MM-DD
};

/**
 * @brief Takes the shared options out of the command line.
 *
 * @param args  Command line with the program name first; the options found
 *              are removed, the rest is left for the program.
 */
SessionOptions takeSessionOptions(std::vector<const char*>& args);

/**
 * @brief Applies --station and --date.
 *
 * Product paths of the config belong to the configured day, so they are
 * cleared and looked up again.
 */
void applySessionOptions(const SessionOptions& options, GnssConfig& cfg);

/**
 * @brief Parses all OBS files of the session and joins them in time order.
 *
 * Sets cfg.crx2rnxPath to the binary found when a file is compressed by
 * Hatanaka.
 *
 * @throws FileNotFoundException when a file or CRX2RNX is missing.
 */
ObsFile loadObservations(GnssConfig& cfg, const std::filesystem::path& workspace);

/// @brief Parses the NAV files of all days of the session.
NavFile loadNavigation(const GnssConfig& cfg);

/**
 * @brief Maps of the ionosphere of CODE for the first day and for extraDays found in the data directory.
 *
 * Days without a file are skipped; a problem with the date or the station is a warning.
 */
std::vector<std::string> findIonexFiles(const GnssConfig& cfg, const std::vector<ProductDate>& extraDays);

/**
 * @brief Reads IONEX files in time order and joins them.
 * @return Nothing when there are no files.
 */
std::optional<IonexFile> readIonexFiles(const std::vector<std::string>& files);

/// @brief Parses the SP3 files of all days of the session; days without a file are skipped.
Sp3File loadOrbits(const GnssConfig& cfg);

/// @brief Parses the CLK files of all days of the session; days without a file are skipped.
ClkFile loadClocks(const GnssConfig& cfg);

/// @brief Precise products of a session, prepared for PPP.
struct PreciseProducts {
    std::shared_ptr<Sp3Orbit> orbit;
    OsbFile                   osb;      ///< Empty when there is no file.
    AntexFile                 antex;    ///< Empty when there is no file.
};

/**
 * @brief Loads SP3, CLK, biases of signals and antennas of the session.
 *
 * Without biases or antennas the result is only less accurate, so a problem
 * with these two files is a warning.
 */
PreciseProducts loadPreciseProducts(const GnssConfig& cfg);

/// @brief Settings of PPP given by the constellations, the elevation mask and the corrections.
PppSolverConfig pppSolverConfig(const GnssConfig& cfg, const PreciseProducts& products);

/**
 * @brief Sets cfg.year and cfg.doy from the observations.
 * @return The following days covered by the observations.
 * @throws DataException when there are no epochs.
 */
std::vector<ProductDate> takeDates(GnssConfig& cfg, const ObsFile& obs);

/**
 * @brief Downloads the inputs of the first day and of extraDays.
 * @param dryRun  Only list what would be downloaded.
 * @return        True when every file is available.
 */
bool downloadInputs(const GnssConfig& cfg, const std::vector<ProductDate>& extraDays,
                    bool dryRun);

} // namespace loki::gnss
