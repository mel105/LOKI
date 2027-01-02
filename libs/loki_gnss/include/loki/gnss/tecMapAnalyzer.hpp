#pragma once

#include <loki/gnss/ionoAnalyzer.hpp>
#include <loki/gnss/ionoConfig.hpp>
#include <loki/gnss/tecMapper.hpp>

#include <cstddef>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

namespace loki::gnss {

/// @brief TEC of one station with its name.
struct NamedStationTec {
    std::string      name;          ///< 4 characters.
    StationTecResult tec;
};

/// @brief One way to get TEC at stations that were left out, and its errors.
struct TecMapCheck {
    std::string  name;
    TecAgreement error;             ///< Map minus station.
    double       medianTecu{std::numeric_limits<double>::quiet_NaN()};   ///< Of absolute values.
};

/// @brief Results of the task "map".
struct TecMapFindings {
    std::vector<TecEpoch>            epochs;
    std::vector<TecGrid>             grids;             ///< By the method of the config.
    std::vector<std::vector<double>> without;           ///< At the points, without their station.
    std::vector<std::vector<double>> back;              ///< At the points, bilinear from the grid.
    std::vector<std::vector<double>> global;            ///< At the points, global maps.
    std::vector<TecMapCheck>         checks;            ///< All methods, powers of IDW and global maps.
    TecAgreement                     backward;          ///< Grid minus points, used ones.
    TecAgreement                     againstGlobal;     ///< Grid minus global maps, all points of the grids.
    loki::math::VariogramFitResult   variogram{};
    double                           smoothing{0.0};
    std::size_t                      nPoints{0}, nLeftOut{0};
};

/**
 * @brief Task "map" of loki_iono: maps of TEC over an area from several stations.
 *
 * Computes the maps, checks them (without whole stations, backward from the
 * grid to the points, against global maps) and writes the protocol, CSV files
 * and an IONEX file.
 */
class TecMapAnalyzer {
public:
    explicit TecMapAnalyzer(const IonoAppConfig& cfg);

    /**
     * @brief Runs the computation and writes its results.
     * @param stations TEC of the stations.
     * @param failed   Stations that could not be used, with the reason, for the protocol.
     * @param maps     Global maps to compare with; nullptr = none.
     * @throws DataException when the stations are too few.
     */
    TecMapFindings run(const std::vector<NamedStationTec>& stations, const std::vector<std::string>& failed,
                       const IonexFile* maps) const;

private:
    void _writeProtocol(const std::vector<NamedStationTec>& stations, const std::vector<std::string>& failed,
                        const TecMapFindings& f) const;
    void _writeTables(const std::vector<NamedStationTec>& stations, const TecMapFindings& f, const IonexFile* maps) const;
    void _writeIonex(const TecMapFindings& f) const;
    [[nodiscard]] std::string _name() const;
    [[nodiscard]] std::filesystem::path _table(const std::string& name) const;

    IonoAppConfig m_cfg;
};

} // namespace loki::gnss
