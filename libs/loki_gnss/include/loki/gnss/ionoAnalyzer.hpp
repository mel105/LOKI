#pragma once

#include <loki/gnss/ionoConfig.hpp>
#include <loki/gnss/stationTec.hpp>

#include <cstddef>
#include <filesystem>
#include <limits>
#include <map>
#include <string>
#include <vector>

namespace loki::gnss {

/// @brief Differences of TEC from the maps: station minus map [TECU].
struct TecAgreement {
    std::size_t n      {0};
    double      mean   {std::numeric_limits<double>::quiet_NaN()};
    double      rms    {std::numeric_limits<double>::quiet_NaN()};
    double      largest{std::numeric_limits<double>::quiet_NaN()};   ///< With its sign.
};

/// @brief Files for the computation.
struct IonoInputs {
    const ObsFile*   obs{nullptr};
    const NavFile*   nav{nullptr};
    const OsbFile*   osb{nullptr};
    const IonexFile* maps{nullptr};     ///< nullptr = nothing to compare with.
};

/// @brief Results of loki_iono for one station.
struct IonoFindings {
    StationTecResult    tec;
    std::vector<double> zenithMapTecu;                  ///< Of the maps at tec.zenith, NaN = unknown.
    std::vector<std::vector<double>> samplesMapTecu;    ///< The same at samples of each arc.
    std::vector<double> biasMapNs;                      ///< Biases of the receiver in the maps, NaN = not there.
    TecAgreement        zenith, samples;
    std::size_t         nRoti{0}, nDisturbed{0};        ///< Values of ROTI, and those over the limit.
};

/// @brief Bias of a receiver in the header of the maps [ns]; NaN when it is not there or maps is nullptr.
double receiverBiasInMaps(const IonexFile* maps, GnssSystem system, const std::string& station);

/// @brief Biases that StationTec should take from the maps; empty for receiver_bias = "estimate".
std::map<GnssSystem, double> knownReceiverBiases(const IonoConfig& cfg, const IonexFile* maps, const std::string& station);

/**
 * @brief Computes TEC over a station, compares it with global maps and writes the protocol and CSV files.
 */
class IonoAnalyzer {
public:
    explicit IonoAnalyzer(const IonoAppConfig& cfg);

    /**
     * @brief Runs the computation and writes its results.
     * @throws DataException without usable observations.
     */
    IonoFindings run(const IonoInputs& in) const;

private:
    void _writeProtocol(const IonoInputs& in, const IonoFindings& f) const;
    void _writeTables(const IonoFindings& f) const;
    [[nodiscard]] std::filesystem::path _table(const std::string& name) const;

    IonoAppConfig m_cfg;
};

} // namespace loki::gnss
