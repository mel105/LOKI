#pragma once

#include <Eigen/Dense>

#include <vector>

namespace loki::geodesy {

/**
 * @brief Attraction of the Earth from spherical harmonics, model EGM2008 to the degree 20.
 *
 * The coordinates are fixed to the Earth. The attraction of a point mass is always a part of it.
 */
class GravityField {
public:

    /// Highest degree in the program.
    static constexpr int MAX_DEGREE = 20;

    /**
     * @brief Chooses the terms.
     * @param degree     0 = point mass, 2 - 20 = terms to this degree.
     * @param flattening False leaves out the term J2.
     * @param others     False leaves out all the terms except J2.
     * @throws DataException for a degree outside 0 - 20.
     */
    explicit GravityField(int degree, bool flattening = true, bool others = true);

    /// @brief Acceleration at a position fixed to the Earth [m/s^2].
    [[nodiscard]] Eigen::Vector3d acceleration(const Eigen::Vector3d& position) const;

private:
    int                 m_degree;
    std::vector<double> m_c, m_s;       ///< Not normalised, by _at().

    /// Index of the term with the degree n and order m.
    static std::size_t _at(int n, int m) { return static_cast<std::size_t>(n * (n + 1) / 2 + m); }
};

} // namespace loki::geodesy
