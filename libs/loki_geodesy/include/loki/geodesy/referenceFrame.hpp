#pragma once

#include <Eigen/Dense>
#include <string>
#include <vector>

namespace loki::geodesy {

/// @brief Realisations of the terrestrial reference systems ITRS and ETRS89.
enum class ReferenceFrame {
    ITRF2020, ITRF2014, ITRF2008, ITRF2005, ITRF2000,
    ETRF2020, ETRF2014, ETRF2000
};

/// @brief Name of a frame, e.g. "ITRF2020".
[[nodiscard]] std::string referenceFrameName(ReferenceFrame frame);

/// @brief Frame of a name such as "ETRF2000".
/// @throws ConfigException for an unknown name.
[[nodiscard]] ReferenceFrame referenceFrameFromString(const std::string& name);

/// @brief Names of all frames.
[[nodiscard]] std::vector<std::string> referenceFrameNames();

/**
 * @brief Similarity transformation of ECEF coordinates with parameters linear in time.
 *
 * X_out = X_in + T + D * X_in + R * X_in (position vector convention), where
 * every parameter is p(t) = p + rate * (t - epoch).
 */
struct HelmertParameters {
    Eigen::Vector3d translation    {Eigen::Vector3d::Zero()};  ///< [m]
    Eigen::Vector3d rotation       {Eigen::Vector3d::Zero()};  ///< About X, Y, Z [rad].
    double          scale          {0.0};                      ///< Scale minus one.
    Eigen::Vector3d translationRate{Eigen::Vector3d::Zero()};  ///< [m/yr]
    Eigen::Vector3d rotationRate   {Eigen::Vector3d::Zero()};  ///< [rad/yr]
    double          scaleRate      {0.0};                      ///< [1/yr]
    double          epoch          {2000.0};                   ///< Decimal year.
};

/// @brief Linear map x_out = matrix * x_in + offset of a state vector.
struct AffineMap {
    Eigen::MatrixXd matrix;
    Eigen::VectorXd offset;
};

/**
 * @brief Map of ECEF positions (size 3) or positions and velocities (size 6, m/yr).
 * @param parameters Parameters of the transformation.
 * @param epoch      Epoch of the coordinates, decimal year.
 * @param size       3 or 6.
 */
[[nodiscard]] AffineMap helmertMap(const HelmertParameters& parameters, double epoch,
                                   Eigen::Index size);

/**
 * @brief Change of the reference frame and of the epoch of ECEF coordinates.
 *
 * The parameters are those published by EUREF (Technical Note 1) for ITRFyy to
 * ETRF2000, ETRF2014 and ETRF2020, as registered in the EPSG database. Two
 * ITRF or two ETRF are connected through a common frame. The transformation
 * itself does not move a point in time: that needs its velocity.
 */
class FrameTransform {
public:

    /**
     * @brief Sets the frames and the epochs.
     * @param input       Frame of the input coordinates.
     * @param output      Frame of the results.
     * @param inputEpoch  Epoch of the input coordinates, decimal year.
     * @param outputEpoch Epoch of the results; the same as inputEpoch when the
     *                    points have no velocity.
     */
    FrameTransform(ReferenceFrame input, ReferenceFrame output,
                   double inputEpoch, double outputEpoch);

    /**
     * @brief The change as a linear map of ECEF states, exact for the covariance too.
     * @param size 3 for positions, 6 for positions and velocities [m/yr].
     * @throws DataException if the epochs differ and there is no velocity.
     */
    [[nodiscard]] AffineMap map(Eigen::Index size) const;

    /// @brief Frame of the input coordinates.
    [[nodiscard]] ReferenceFrame input() const noexcept { return m_input; }

    /// @brief Frame of the results.
    [[nodiscard]] ReferenceFrame output() const noexcept { return m_output; }

    /// @brief Epoch of the input coordinates, decimal year.
    [[nodiscard]] double inputEpoch() const noexcept { return m_inputEpoch; }

    /// @brief Epoch of the results, decimal year.
    [[nodiscard]] double outputEpoch() const noexcept { return m_outputEpoch; }

private:
    ReferenceFrame m_input;
    ReferenceFrame m_output;
    double         m_inputEpoch;
    double         m_outputEpoch;
};

} // namespace loki::geodesy
