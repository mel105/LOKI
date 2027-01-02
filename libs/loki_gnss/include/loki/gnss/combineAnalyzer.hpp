#pragma once

#include <loki/gnss/tropoCombiner.hpp>
#include <loki/gnss/tropoConfig.hpp>

#include <string>
#include <vector>

namespace loki::gnss {

/// @brief Place given by the user.
struct CombinePoint {
    std::string  name;
    PlaceWeather weather;
};

/// @brief Results of the task "combine".
struct CombineFindings {
    CombineVariant                   variant{CombineVariant::GNSS};
    std::vector<std::string>         changedHeights;     ///< Used stations whose height over the sea level was computed from the geoid.
    std::vector<CombineCheck>        checks;             ///< All variants for every group of stations.
    StationDelays            without;            ///< ZTD at every station and time without this station.
    StationDelays            model;              ///< ZTD of the weather model.
    std::vector<CombinePoint>        points;
};

/**
 * @brief Task "combine" of loki_tropo: zenith delays and water vapour over an area.
 *
 * Reads the network, ERA5 and points of the user, computes maps and delays at the
 * points for one day and tests all variants at stations that were left out. Writes
 * the protocol and the files _map, _stations, _times, _check and _points.
 */
class CombineAnalyzer {
public:
    explicit CombineAnalyzer(const TropoAppConfig& cfg) : m_cfg(cfg) {}

    /// @throws LOKIException for missing or wrong input.
    CombineFindings run() const;

private:
    void _writeProtocol(const TropoCombiner& c, const CombineFindings& f, bool terrain) const;
    void _writeTables(const TropoCombiner& c, const CombineFindings& f) const;
    void _writeMap(const TropoCombiner& c, const CombineFindings& f, const WeatherGrid& model) const;
    std::filesystem::path _path(const std::string& table) const;

    TropoAppConfig m_cfg;
};

} // namespace loki::gnss
