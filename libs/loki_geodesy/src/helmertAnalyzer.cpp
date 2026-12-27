#include <loki/geodesy/helmertAnalyzer.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/geodesy/coordConverter.hpp>
#include <loki/geodesy/propagationCheck.hpp>

#include <algorithm>
#include <cmath>
#include <unordered_map>

using namespace loki;
using namespace loki::math;

namespace loki::geodesy {

namespace {

constexpr double MAX_HEIGHT_M = 1.0e5;    // higher or lower points are not on the Earth surface

/// Cartesian or plane coordinates of a file with their covariances, empty without the accuracy.
struct CartesianPoints {
    std::vector<CoordVector> positions;
    std::vector<CoordMatrix> covariances;
};

CartesianPoints cartesian(const loki::io::GeodesyLoadResult& file, const HelmertSystemConfig& c)
{
    const Ellipsoid        ell    = makeEllipsoid(c.ellipsoid);
    const InputCoordSystem system = inputCoordSystemFromString(c.input.coordSystem);
    const CoordConverter   converter(system, InputCoordSystem::ECEF, ell, {});
    CartesianPoints        out;
    for (std::size_t i = 0; i < file.positions.size(); ++i) {
        const Eigen::VectorXd& p = file.positions[i];
        if (p.size() == 2) {
            out.positions.emplace_back(p);
            if (file.covariances.empty()) continue;
            const double unit = metresPerLengthUnit(c.lengthUnit);
            out.covariances.emplace_back(unit * unit * file.covariances[i]);
            try {
                (void)covarianceFactor(out.covariances.back());
            } catch (const DataException& ex) {
                throw DataException("Point '" + file.names[i] + "': " + ex.what());
            }
            continue;
        }
        Eigen::MatrixXd        s = Eigen::MatrixXd::Zero(3, 3);
        try {
            if (!file.covariances.empty()) {
                s = covarianceInPositionUnits(file.covariances[i], system, p, c.lengthUnit,
                                              c.angleUnit, ell);
                (void)covarianceFactor(s);      // refuses an invalid matrix
            }
        } catch (const DataException& ex) {
            throw DataException("Point '" + file.names[i] + "': " + ex.what());
        }
        const StateWithCovariance state = converter.convert(p, s);
        out.positions.emplace_back(state.position);
        if (!file.covariances.empty()) out.covariances.emplace_back(state.covariance);
    }
    return out;
}

/// Index of each point by its name.
std::unordered_map<std::string, std::size_t> indexOf(const loki::io::GeodesyLoadResult& file)
{
    if (file.names.size() != file.positions.size()) {
        throw DataException("HelmertAnalyzer: the points must have names.");
    }
    std::unordered_map<std::string, std::size_t> index;
    for (std::size_t i = 0; i < file.names.size(); ++i) {
        if (!index.emplace(file.names[i], i).second) {
            throw DataException("Point '" + file.names[i] + "' is twice in "
                                + file.filePath.filename().string() + ".");
        }
    }
    return index;
}

CoordMatrix covarianceOf(const CartesianPoints& p, std::size_t i)
{
    const Eigen::Index n = p.positions[i].size();
    return p.covariances.empty() ? CoordMatrix::Zero(n, n) : p.covariances[i];
}

TransformModel modelFromString(const std::string& name)
{
    if (name == "similarity_3d") return TransformModel::SIMILARITY_3D;
    if (name == "congruent_2d")  return TransformModel::CONGRUENT_2D;
    if (name == "similarity_2d") return TransformModel::SIMILARITY_2D;
    if (name == "affine_2d")     return TransformModel::AFFINE_2D;
    throw ConfigException("HelmertAnalyzer: unknown model '" + name + "'.");
}

} // namespace

HelmertAnalyzer::HelmertAnalyzer(const HelmertAppConfig& cfg)
    : m_cfg(cfg)
    , m_targetEllipsoid(makeEllipsoid(cfg.helmert.target.ellipsoid))
{}

HelmertResult HelmertAnalyzer::estimate(const loki::io::GeodesyLoadResult& source,
                                        const loki::io::GeodesyLoadResult& target) const
{
    const HelmertConfig&  c     = m_cfg.helmert;
    const auto            index = indexOf(target);
    (void)indexOf(source);                      // refuses repeated names
    const CartesianPoints from  = cartesian(source, c.source);
    const CartesianPoints to    = cartesian(target, c.target);

    HelmertResult               result;
    std::vector<IdenticalPoint> identical;
    result.knownAccuracy = !from.covariances.empty() || !to.covariances.empty();
    for (std::size_t i = 0; i < source.names.size(); ++i) {
        HelmertPoint p;
        p.id     = source.names[i];
        p.source = from.positions[i];
        if (const auto match = index.find(p.id); match != index.end()) {
            const std::size_t k = match->second;
            p.residual = identical.size();
            identical.push_back({p.id, p.source, to.positions[k], covarianceOf(from, i),
                                 covarianceOf(to, k)});
        }
        result.points.push_back(std::move(p));
    }
    result.targetOnly = target.names.size() - identical.size();
    if (identical.empty()) {
        throw DataException("HelmertAnalyzer: the files have no point with the same name. The "
                            "first column must hold the names of the points.");
    }

    HelmertSettings settings;
    settings.model          = modelFromString(c.model);
    settings.estimated      = c.estimated;
    settings.knownAccuracy  = result.knownAccuracy;
    settings.scaleBySigma0  = c.variance == "a_posteriori";
    settings.removeOutliers = c.outliers == "remove";
    settings.significance   = c.significance;
    result.estimate         = estimateHelmert(identical, settings);

    result.onEarth = true;
    for (std::size_t i = 0; i < result.points.size(); ++i) {
        HelmertPoint& p = result.points[i];
        p.transformed   = result.estimate.transform.apply(p.source);
        if (!p.residual) {
            p.covariance = result.estimate.transformedCovariance(p.source, covarianceOf(from, i));
        }
        // The centre of the Earth has no latitude; local coordinates end here.
        if (p.transformed.size() == 3 && p.transformed.norm() > 0.5 * m_targetEllipsoid.b) {
            p.geodetic = ecef2geod({p.transformed.x(), p.transformed.y(), p.transformed.z()},
                                   m_targetEllipsoid);
        }
        result.onEarth = result.onEarth && p.geodetic && std::abs(p.geodetic->h) <= MAX_HEIGHT_M;
    }
    if (!result.onEarth) {
        for (HelmertPoint& p : result.points) p.geodetic.reset();
    }
    return result;
}

HelmertResult HelmertAnalyzer::run(const loki::io::GeodesyLoadResult& source,
                                   const loki::io::GeodesyLoadResult& target) const
{
    HelmertResult result = estimate(source, target);
    const HelmertEstimate& e = result.estimate;
    LOKI_INFO("HelmertAnalyzer: " + std::to_string(e.points.size()) + " identical points, "
              + std::to_string(result.points.size() - e.points.size())
              + " points to transform, " + std::to_string(e.iterations) + " iterations");
    if (!result.knownAccuracy) {
        LOKI_INFO("HelmertAnalyzer: the files have no accuracy, all points have the same weight.");
    }
    if (e.mirrored) {
        LOKI_WARNING("HelmertAnalyzer: the points fit much better after a reflection. Two axes are "
                     "swapped or one has the opposite direction in one of the files.");
    }
    if (result.targetOnly > 0) {
        LOKI_INFO("HelmertAnalyzer: " + std::to_string(result.targetOnly)
                  + " point(s) are only in the target file and are not used.");
    }
    for (const HelmertPoint& p : result.points) {
        if (!p.residual) continue;
        const HelmertResidual& r = e.points[*p.residual];
        if (!r.used) LOKI_WARNING("HelmertAnalyzer: point '" + p.id + "' was left out as an outlier.");
        else if (r.suspicious) LOKI_WARNING("HelmertAnalyzer: point '" + p.id
                                            + "' does not fit, it may have a gross error.");
    }
    const std::string dataset = source.filePath.stem().string();
    _writeProtocol(result, dataset);
    _writeCsv(result, dataset);
    return result;
}

} // namespace loki::geodesy
