#pragma once

#include <loki/geodesy/deformationConfig.hpp>
#include <loki/geodesy/plateLoader.hpp>
#include <loki/geodesy/plateMotion.hpp>

namespace loki::geodesy {

/**
 * @brief Program loki_deformation, task "plate": rotation of tectonic plates.
 */
class PlateAnalyzer {
public:

    /// @brief Keeps the configuration; the output directories are used by run().
    explicit PlateAnalyzer(const DeformationAppConfig& cfg);

    /**
     * @brief Estimates the rotations and writes the protocol and the CSV tables.
     * @throws DataException, see estimatePlateMotion().
     */
    PlateMotion run(const PlateData& data) const;

    /// @brief Same as run() without writing files.
    [[nodiscard]] PlateMotion estimate(const PlateData& data) const;

private:
    DeformationAppConfig m_cfg;

    void _writeProtocol(const PlateData& data, const PlateMotion& m) const;
    void _writeCsv     (const PlateData& data, const PlateMotion& m) const;
};

} // namespace loki::geodesy
