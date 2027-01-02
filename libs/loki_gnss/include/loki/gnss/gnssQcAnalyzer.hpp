#pragma once

#include <loki/gnss/gnssQcConfig.hpp>
#include <loki/gnss/obsQuality.hpp>

#include <string>
#include <vector>

namespace loki::gnss {

/// @brief Verdict of the quality control, from the best to the worst.
enum class QcVerdict { GOOD, WARNING, BAD };

/// @brief "GOOD", "WARNING" or "BAD".
std::string verdictName(QcVerdict verdict);

/**
 * @brief One checked property of a file.
 */
struct QcCheck {
    std::string name;
    QcVerdict   verdict{QcVerdict::GOOD};
    std::string reason;             ///< What was found, with the limit when it was exceeded.
};

/**
 * @brief Checks of an OBS file against the limits.
 *
 * @param obs     Parsed file, for its header.
 * @param result  Findings of ObsQuality.
 * @param limits  Limits of the verdicts.
 */
std::vector<QcCheck> rateObservations(const ObsFile& obs, const ObsQualityResult& result,
                                      const GnssQcLimits& limits);

/// @brief The worst verdict, GOOD without checks.
QcVerdict worstVerdict(const std::vector<QcCheck>& checks);

/**
 * @brief Runs the quality control and writes the protocol and the CSV files.
 */
class GnssQcAnalyzer {
public:
    explicit GnssQcAnalyzer(const GnssQcAppConfig& cfg);

    /**
     * @brief Checks the observations.
     * @param obs  Observations of the session.
     * @param nav  Broadcast ephemerides, nullptr when there is no NAV file.
     * @return     The worst verdict.
     */
    QcVerdict run(const ObsFile& obs, const NavFile* nav) const;

private:
    void _writeProtocol(const ObsFile& obs, const ObsQualityResult& r,
                        const std::vector<QcCheck>& checks) const;
    void _writeTables(const ObsQualityResult& r) const;

    GnssQcAppConfig m_cfg;
};

} // namespace loki::gnss
