#pragma once

#include <loki/gnss/correctionModel.hpp>
#include <loki/gnss/gnssTypes.hpp>

#include <array>
#include <cstddef>
#include <memory>

namespace loki::gnss {

/**
 * @brief Klobuchar single-frequency ionosphere delay model (IS-GPS-200 20.3.3.5.2.5).
 *
 * Returns the ionosphere path delay in metres at the frequency of the signal;
 * the model itself gives it for L1.
 * The model coefficients (alpha, beta) are broadcast in the GPS NAV header.
 *
 * Accuracy: ~50 % of the actual ionosphere delay is removed on average.
 * Suitable for SPP. PPP removes the ionosphere by two frequencies.
 */
class KlobucharModel : public CorrectionModel {
public:
    /**
     * @brief Constructs the model with Klobuchar coefficients from the NAV header.
     * @param alpha  Four alpha coefficients [s, s/semi-circle, s/semi-circle^2, s/semi-circle^3].
     * @param beta   Four beta  coefficients [s, s/semi-circle, s/semi-circle^2, s/semi-circle^3].
     */
    explicit KlobucharModel(const std::array<double, 4>& alpha,
                             const std::array<double, 4>& beta);

    /**
     * @brief Computes the ionosphere path delay.
     * @param in  Geometry: lat/lon [rad], elevation [rad], azimuth [rad], gpsSow [s], frequencyHz.
     * @return    Delay [m]. Returns 0.0 if the result is non-finite or out of range.
     */
    double delay(const CorrectionInput& in) const override;

private:
    std::array<double, 4> m_alpha;
    std::array<double, 4> m_beta;

    static constexpr double SPEED_OF_LIGHT = 299792458.0;
};

/**
 * @brief Ionosphere delay from maps of electrons (IONEX) of CODE or of loki_iono.
 *
 * The vertical TEC is taken where the signal crosses the layer of the maps and
 * stretched by the mapping function of CODE (by the plain layer when the file
 * says COSZ). Where the maps have no value, outside their area, the fallback
 * model is used, scaled to the TEC of the maps over the station. Outside the
 * time of the maps it is used as it is.
 */
class IonexModel : public CorrectionModel {
public:
    /**
     * @brief Takes the maps and the model for places without a value.
     * @param maps      Maps in time order.
     * @param fallback  May be null, delay() is then NaN where the maps have no value.
     */
    explicit IonexModel(IonexFile maps, std::unique_ptr<CorrectionModel> fallback = nullptr);

    /// @brief Ionosphere path delay at the frequency of the signal [m].
    double delay(const CorrectionInput& in) const override;

    /// @brief Share of the delays computed so far that came from the maps [%], 0 when none was.
    double mapPercent() const;

private:
    IonexFile                        m_maps;
    std::unique_ptr<CorrectionModel> m_fallback;
    bool                             m_modified;        ///< Mapping function of CODE.
    mutable std::size_t              m_nFromMaps{0};
    mutable std::size_t              m_nAll{0};
};

} // namespace loki::gnss
