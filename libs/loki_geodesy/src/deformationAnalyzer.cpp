#include <loki/geodesy/deformationAnalyzer.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

using namespace loki;

namespace loki::geodesy {

namespace {

/// Above it the linear strain differs from the exact one by more than 0.5 ppm.
constexpr double LARGE_DEFORMATION = 1.0e-3;

EpochDatum datumOf(const std::string& name)
{
    if (name == "shift") return EpochDatum::SHIFT;
    if (name == "rigid") return EpochDatum::RIGID;
    if (name == "similarity") return EpochDatum::SIMILARITY;
    return EpochDatum::GIVEN;
}

bool isLarge(const StrainEstimate& s)
{
    return std::max({std::abs(s.largest.value), std::abs(s.smallest.value),
                     std::abs(s.rotation.value)}) > LARGE_DEFORMATION;
}

} // namespace

DeformationAnalyzer::DeformationAnalyzer(const DeformationAppConfig& cfg) : m_cfg(cfg) {}

DeformationResult DeformationAnalyzer::estimate(const DeformationData& data) const
{
    const DeformationConfig& c = m_cfg.deformation;
    EpochSettings            settings;
    settings.datum        = datumOf(c.datum);
    settings.significance = c.significance;
    settings.power        = c.power;
    settings.dof          = c.degreesOfFreedom > 0 ? c.degreesOfFreedom : data.dof;
    if (data.freeNetwork && settings.datum == EpochDatum::GIVEN) {
        throw ConfigException("A free network has no fixed system: set deformation.datum to "
                              "\"rigid\", or to \"similarity\" if no distances were measured.");
    }
    for (const std::string& id : c.referencePoints) {
        const auto it = std::find(data.ids.begin(), data.ids.end(), id);
        if (it == data.ids.end()) {
            throw ConfigException("Reference point '" + id + "' is not in both epochs.");
        }
        const auto p = static_cast<std::size_t>(it - data.ids.begin());
        if (std::find(settings.reference.begin(), settings.reference.end(), p)
            == settings.reference.end()) {
            settings.reference.push_back(p);
        }
    }

    DeformationResult r;
    r.dof    = settings.dof;
    r.epochs = compareEpochs(data.first, data.second, data.covariance1, data.covariance2, settings);
    std::vector<Eigen::Vector2d> movements;
    std::vector<std::size_t>     free;
    for (std::size_t p = 0; p < data.ids.size(); ++p) {
        movements.push_back(r.epochs.points[p].movement);
        if (r.epochs.points[p].status != PointStatus::FIXED) free.push_back(p);
    }
    try {
        r.strain = estimateStrain(data.first, movements, r.epochs.covariance, free, c.significance, r.dof);
    } catch (const DataException& e) {
        LOKI_WARNING(std::string("DeformationAnalyzer: ") + e.what());
    }
    r.triangles = triangleStrains(data.first, movements, r.epochs.covariance,
                                  c.minTriangleAngleDeg * std::numbers::pi / 180.0, r.dof);
    return r;
}

DeformationResult DeformationAnalyzer::run(const DeformationData& data) const
{
    DeformationResult r     = estimate(data);
    const auto        moved = std::count_if(r.epochs.points.begin(), r.epochs.points.end(),
        [](const PointMovement& m) { return m.status == PointStatus::MOVED; });
    LOKI_INFO("DeformationAnalyzer: " + std::to_string(moved) + " of " + std::to_string(data.ids.size())
              + " points moved, " + std::to_string(r.triangles.size()) + " triangles");
    if (!r.epochs.stableFound) {
        LOKI_WARNING("DeformationAnalyzer: no group of stable points was found, the movements are "
                     "relative to the mean of all reference points.");
    }
    if ((r.strain && isLarge(*r.strain))
        || std::any_of(r.triangles.begin(), r.triangles.end(),
                       [](const TriangleStrain& t) { return isLarge(t.strain); })) {
        LOKI_WARNING("DeformationAnalyzer: the deformation is large (over 1000 ppm), the strain "
                     "tensor is only approximate.");
    }
    _writeProtocol(data, r);
    _writeCsv(data, r);
    return r;
}

} // namespace loki::geodesy
