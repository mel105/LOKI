#pragma once

#include <loki/gnss/broadcastQuality.hpp>
#include <loki/gnss/clockQuality.hpp>
#include <loki/gnss/gnssQcConfig.hpp>
#include <loki/gnss/obsQuality.hpp>
#include <loki/gnss/orbitQuality.hpp>

#include <optional>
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

/// @brief Checks of an SP3 file against the limits.
std::vector<QcCheck> rateOrbits(const OrbitQualityResult& result, const GnssQcLimits& limits);

/**
 * @brief Checks of satellite clocks against the limits.
 * @param agreement  Comparison with the clocks in SP3, nullptr when there are not both.
 */
std::vector<QcCheck> rateClocks(const ClockQualityResult& result, const ClockAgreement* agreement,
                                const GnssQcLimits& limits);

/// @brief Checks of a NAV file against the limits.
std::vector<QcCheck> rateBroadcast(const BroadcastQualityResult& result, const GnssQcLimits& limits);

/// @brief The worst verdict, GOOD without checks.
QcVerdict worstVerdict(const std::vector<QcCheck>& checks);

/// @brief Files to check; nullptr = there is no such file.
struct QcInputs {
    const ObsFile*   obs{nullptr};
    const NavFile*   nav{nullptr};
    const Sp3File*   sp3{nullptr};
    const ClkFile*   clk{nullptr};
    const AntexFile* antex{nullptr};    ///< Antennas of satellites for the comparison of NAV with SP3.
};

/// @brief Checks of one file.
struct QcFile {
    std::string          kind;          ///< "OBS", "SP3", "CLK" or "NAV".
    std::vector<QcCheck> checks;
};

/// @brief Everything found in the files.
struct QcFindings {
    std::vector<QcFile>                   files;
    std::optional<ObsQualityResult>       observations;
    std::optional<OrbitQualityResult>     orbits;
    std::optional<ClockQualityResult>     clocks;       ///< Of the CLK file, without it of SP3.
    std::optional<BroadcastQualityResult> broadcast;
};

namespace qcreport {
class TextReport;
}

/**
 * @brief Runs the quality control and writes the protocol and the CSV files.
 */
class GnssQcAnalyzer {
public:
    explicit GnssQcAnalyzer(const GnssQcAppConfig& cfg);

    /**
     * @brief Checks all the given files.
     * @throws DataException if there is nothing to check: no OBS, SP3 or CLK.
     */
    QcFindings run(const QcInputs& in) const;

private:
    void _writeProtocol(const QcInputs& in, const QcFindings& f) const;
    void _reportObservations(qcreport::TextReport& p, const ObsFile& obs, const ObsQualityResult& r) const;
    void _reportOrbits(qcreport::TextReport& p, const Sp3File& sp3, const OrbitQualityResult& r) const;
    void _reportClocks(qcreport::TextReport& p, const ClockQualityResult& r) const;
    void _reportBroadcast(qcreport::TextReport& p, const BroadcastQualityResult& r) const;
    void _writeObservationTables(const ObsQualityResult& r) const;
    void _writeOrbitTables(const OrbitQualityResult& r) const;
    void _writeClockTable(const ClockQualityResult& r) const;
    void _writeBroadcastTable(const BroadcastQualityResult& r) const;
    [[nodiscard]] std::filesystem::path _table(const std::string& name) const;

    GnssQcAppConfig m_cfg;
};

} // namespace loki::gnss
