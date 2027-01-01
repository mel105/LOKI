#pragma once

#include <loki/geodesy/lagrangeOrbit.hpp>
#include <loki/geodesy/orbitConfig.hpp>
#include <loki/geodesy/orbitLoader.hpp>
#include <loki/geodesy/satellitePass.hpp>
#include <loki/geodesy/timeZone.hpp>

#include <optional>
#include <string>
#include <vector>

namespace loki::geodesy {

/// @brief Satellite at one time.
struct OrbitPoint {
    SkyTime         time;
    OrbitState      inertial;           ///< GCRS.
    OrbitState      fixed;              ///< Fixed to the Earth.
    double          latitude{0.0};      ///< Of the point under the satellite, geodetic [deg].
    double          longitude{0.0};     ///< In (-180, 180] [deg].
    double          height{0.0};        ///< Over the ellipsoid [m].
    bool            sunlit{false};
    OrbitElements   elements;           ///< Of the ellipse that touches the orbit at this time.
    /// Orbit minus the ellipse of the first point: up, along the flight, across it [m].
    Eigen::Vector3d departure{Eigen::Vector3d::Zero()};
};

/// @brief How far one force alone moves the satellite from the ellipse.
struct ForceInfluence {
    std::string         name;
    std::vector<double> distance;       ///< For every point [m].
};

/// @brief Result of the task "orbit".
struct OrbitTrack {
    OrbitInput                  input;
    std::vector<OrbitPoint>     points;
    std::vector<ForceInfluence> influences;
    double                      nodeRate{0.0};      ///< Mean turning of the node in the points [rad/s].
};

/// @brief Passes of one satellite.
struct SatellitePasses {
    OrbitInput                 input;
    std::vector<SatellitePass> passes;
};

/// @brief Orbit with some of the forces, fitted to the same positions.
struct ModelFit {
    std::string         name;           ///< "ellipse", "flattening", "gravity", "moon", "sun", "sunlight" = the last force added.
    double              rms{0.0};       ///< Distance from the used positions [m], NaN = the model does not fit at all.
    std::vector<double> distance;       ///< From every position [m].
};

/// @brief Result of the task "fit".
struct DeterminedOrbit {
    PositionInput         input;
    OrbitFit              fit;
    std::vector<ModelFit> models;       ///< From the ellipse to the complete model.
};

/// @brief Elements at one time in the task "lagrange".
struct MeanElementsPoint {
    SkyTime       time;
    OrbitElements mean;                 ///< By the equations of Lagrange.
    OrbitElements osculating;           ///< Of the numerical orbit.
    OrbitElements numericalMean;        ///< Of the numerical orbit without the periodic changes.
    double        axis{0.0};            ///< Difference of the semi-major axes, Lagrange minus numerical [m].
    double        shape{0.0};           ///< Distance of the centres of the ellipses in their plane [m].
    double        plane{0.0};           ///< Largest distance of the planes on the orbit [m].
};

/// @brief Result of the task "lagrange".
struct MeanElementsTrack {
    OrbitInput                     input;
    bool                           compared{false};     ///< The numerical orbit was computed.
    std::vector<MeanElementsPoint> points;
    std::vector<ForceRates>        forces;              ///< Mean rates in the interval.
    ElementRates                   total;
    std::optional<OrbitResonance>  resonance;
    std::optional<double>          sunSynchronous;      ///< Inclination for the same size and shape [rad].
    TrackRepetition                track;
};

/**
 * @brief Program loki_orbit: orbits of satellites, their tracks on the Earth and passes over a place.
 *
 * Each run function computes one task and writes its protocol and CSV tables.
 */
class OrbitAnalyzer {
public:

    /// @brief Keeps the configuration; the output directories are used by the run functions.
    explicit OrbitAnalyzer(const OrbitAppConfig& cfg);

    /// @brief Runs the task of the configuration.
    void run() const;

    /// @brief Task "elements": elements, position and velocity of all the orbits.
    void runElements(const std::vector<OrbitInput>& orbits) const;

    /// @brief Task "orbit" for one satellite.
    OrbitTrack runOrbit(const OrbitInput& orbit) const;

    /// @brief Task "passes" for all the satellites.
    std::vector<SatellitePasses> runPasses(const std::vector<OrbitInput>& orbits) const;

    /// @brief Task "fit": orbit from positions.
    DeterminedOrbit runFit(const PositionInput& positions) const;

    /// @brief Task "lagrange": slow changes of the elements.
    MeanElementsTrack runLagrange(const OrbitInput& orbit) const;

    /// @brief Mean elements in the interval of the config without writing files.
    [[nodiscard]] MeanElementsTrack meanElements(const OrbitInput& orbit) const;

    /// @brief Orbit from positions and the comparison of models without writing files.
    [[nodiscard]] DeterminedOrbit determine(const PositionInput& positions) const;

    /// @brief Positions in the interval of the config without writing files.
    [[nodiscard]] OrbitTrack track(const OrbitInput& orbit) const;

    /// @brief Passes in the interval of the config without writing files.
    [[nodiscard]] SatellitePasses passes(const OrbitInput& orbit) const;

private:
    OrbitAppConfig m_cfg;
    TimeZone       m_zone;

    [[nodiscard]] std::string _dataset() const;
    [[nodiscard]] SkyTime     _start(const OrbitInput& orbit) const;

    void _writeElements(const std::vector<OrbitInput>& orbits) const;
    void _writeOrbit   (const OrbitTrack& r) const;
    void _writeFit     (const DeterminedOrbit& r) const;
    void _writeLagrange(const MeanElementsTrack& r) const;
    void _writePasses  (const std::vector<SatellitePasses>& r) const;
};

} // namespace loki::geodesy
