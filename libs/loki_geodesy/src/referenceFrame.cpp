#include <loki/geodesy/referenceFrame.hpp>

#include <loki/core/exceptions.hpp>

#include <array>
#include <numbers>
#include <utility>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double MM      = 1.0e-3;
constexpr double PPB     = 1.0e-9;
constexpr double MAS2RAD = std::numbers::pi / (180.0 * 3600.0 * 1000.0);

constexpr std::array<std::pair<ReferenceFrame, const char*>, 8> NAMES{{
    {ReferenceFrame::ITRF2020, "ITRF2020"}, {ReferenceFrame::ITRF2014, "ITRF2014"},
    {ReferenceFrame::ITRF2008, "ITRF2008"}, {ReferenceFrame::ITRF2005, "ITRF2005"},
    {ReferenceFrame::ITRF2000, "ITRF2000"}, {ReferenceFrame::ETRF2020, "ETRF2020"},
    {ReferenceFrame::ETRF2014, "ETRF2014"}, {ReferenceFrame::ETRF2000, "ETRF2000"}}};

/// Published parameters in mm, mas and ppb, the rates per year.
struct Published {
    ReferenceFrame        itrf;
    ReferenceFrame        etrf;
    std::array<double, 3> t, tRate, r, rRate;
    double                d, dRate, epoch;
};

using F = ReferenceFrame;

// EUREF Technical Note 1. EPSG 10586, 10587, 10573, 8405, 8880, 10574, 7951, 8869,
// 10575, 7950, 8870, 10576, 7941, 8871, 10577.
constexpr std::array<Published, 15> PUBLISHED{{
    {F::ITRF2020, F::ETRF2000, {53.8, 51.8, -82.2}, {0.1, 0.0, -1.7},
     {2.106, 12.740, -20.592}, {0.081, 0.490, -0.792}, 2.25, 0.11, 2015.0},
    {F::ITRF2020, F::ETRF2014, {-1.4, -0.9, 1.4}, {0.0, -0.1, 0.2},
     {2.210, 13.806, -20.020}, {0.085, 0.531, -0.770}, -0.42, 0.0, 2015.0},
    {F::ITRF2020, F::ETRF2020, {0.0, 0.0, 0.0}, {0.0, 0.0, 0.0},
     {2.236, 13.494, -19.578}, {0.086, 0.519, -0.753}, 0.0, 0.0, 2015.0},
    {F::ITRF2014, F::ETRF2000, {54.7, 52.2, -74.1}, {0.1, 0.1, -1.9},
     {1.701, 10.290, -16.632}, {0.081, 0.490, -0.792}, 2.12, 0.11, 2010.0},
    {F::ITRF2014, F::ETRF2014, {0.0, 0.0, 0.0}, {0.0, 0.0, 0.0},
     {1.785, 11.151, -16.170}, {0.085, 0.531, -0.770}, 0.0, 0.0, 2010.0},
    {F::ITRF2014, F::ETRF2020, {1.4, 0.9, -1.4}, {0.0, 0.1, -0.2},
     {2.236, 13.494, -19.578}, {0.086, 0.519, -0.753}, 0.42, 0.0, 2015.0},
    {F::ITRF2008, F::ETRF2000, {52.1, 49.3, -58.5}, {0.1, 0.1, -1.8},
     {0.891, 5.390, -8.712}, {0.081, 0.490, -0.792}, 1.34, 0.08, 2000.0},
    {F::ITRF2008, F::ETRF2014, {-1.6, -1.9, -2.4}, {0.0, 0.0, 0.1},
     {1.785, 11.151, -16.170}, {0.085, 0.531, -0.770}, 0.02, -0.03, 2010.0},
    {F::ITRF2008, F::ETRF2020, {-0.2, -1.0, -3.3}, {0.0, 0.1, -0.1},
     {2.236, 13.494, -19.578}, {0.086, 0.519, -0.753}, 0.29, -0.03, 2015.0},
    {F::ITRF2005, F::ETRF2000, {54.1, 50.2, -53.8}, {-0.2, 0.1, -1.8},
     {0.891, 5.390, -8.712}, {0.081, 0.490, -0.792}, 0.40, 0.08, 2000.0},
    {F::ITRF2005, F::ETRF2014, {-2.6, -1.0, 2.3}, {-0.3, 0.0, 0.1},
     {1.785, 11.151, -16.170}, {0.085, 0.531, -0.770}, -0.92, -0.03, 2010.0},
    {F::ITRF2005, F::ETRF2020, {-2.7, -0.1, 1.4}, {-0.3, 0.1, -0.1},
     {2.236, 13.494, -19.578}, {0.086, 0.519, -0.753}, -0.65, -0.03, 2015.0},
    {F::ITRF2000, F::ETRF2000, {54.0, 51.0, -48.0}, {0.0, 0.0, 0.0},
     {0.891, 5.390, -8.712}, {0.081, 0.490, -0.792}, 0.0, 0.0, 2000.0},
    {F::ITRF2000, F::ETRF2014, {-0.7, -1.2, 26.1}, {-0.1, -0.1, 1.9},
     {1.785, 11.151, -16.170}, {0.085, 0.531, -0.770}, -2.12, -0.11, 2010.0},
    {F::ITRF2000, F::ETRF2020, {0.2, -0.8, 34.2}, {-0.1, 0.0, 1.7},
     {2.236, 13.494, -19.578}, {0.086, 0.519, -0.753}, -2.25, -0.11, 2015.0}}};

bool isEtrf(ReferenceFrame f) noexcept
{
    return f == F::ETRF2020 || f == F::ETRF2014 || f == F::ETRF2000;
}

HelmertParameters itrfToEtrf(ReferenceFrame itrf, ReferenceFrame etrf)
{
    for (const Published& p : PUBLISHED) {
        if (p.itrf != itrf || p.etrf != etrf) continue;
        const auto vector = [](const std::array<double, 3>& v, double unit) {
            return Eigen::Vector3d(v[0] * unit, v[1] * unit, v[2] * unit);
        };
        HelmertParameters h;
        h.translation     = vector(p.t, MM);
        h.translationRate = vector(p.tRate, MM);
        h.rotation        = vector(p.r, MAS2RAD);
        h.rotationRate    = vector(p.rRate, MAS2RAD);
        h.scale           = p.d * PPB;
        h.scaleRate       = p.dRate * PPB;
        h.epoch           = p.epoch;
        return h;
    }
    throw AlgorithmException("FrameTransform: no parameters from " + referenceFrameName(itrf)
                             + " to " + referenceFrameName(etrf) + ".");
}

/// second after first.
AffineMap compose(const AffineMap& second, const AffineMap& first)
{
    return {second.matrix * first.matrix, second.matrix * first.offset + second.offset};
}

AffineMap inverse(const AffineMap& m)
{
    const Eigen::MatrixXd inv = m.matrix.partialPivLu().inverse();
    return {inv, -inv * m.offset};
}

/// Scale (a) and rotation (r) of the position vector convention: a * I + [r x].
Eigen::Matrix3d scaleRotation(double a, const Eigen::Vector3d& r)
{
    Eigen::Matrix3d m;
    m <<     a, -r(2),  r(1),
          r(2),     a, -r(0),
         -r(1),  r(0),     a;
    return m;
}

AffineMap frameMap(ReferenceFrame from, ReferenceFrame to, double epoch, Eigen::Index size)
{
    if (from == to) return {Eigen::MatrixXd::Identity(size, size), Eigen::VectorXd::Zero(size)};
    const auto direct = [&](ReferenceFrame itrf, ReferenceFrame etrf) {
        return helmertMap(itrfToEtrf(itrf, etrf), epoch, size);
    };
    if (!isEtrf(from) && isEtrf(to)) return direct(from, to);
    if (isEtrf(from) && !isEtrf(to)) return inverse(direct(to, from));
    if (isEtrf(from)) return compose(direct(F::ITRF2020, to), inverse(direct(F::ITRF2020, from)));
    // All ITRF have the same rotation to ETRF2020, it cancels here.
    return compose(inverse(direct(to, F::ETRF2020)), direct(from, F::ETRF2020));
}

} // namespace

std::string referenceFrameName(ReferenceFrame frame)
{
    for (const auto& [f, name] : NAMES) {
        if (f == frame) return name;
    }
    return "UNKNOWN";
}

ReferenceFrame referenceFrameFromString(const std::string& name)
{
    for (const auto& [f, known] : NAMES) {
        if (name == known) return f;
    }
    throw ConfigException("Unknown reference frame '" + name + "'.");
}

std::vector<std::string> referenceFrameNames()
{
    std::vector<std::string> names;
    for (const auto& entry : NAMES) names.emplace_back(entry.second);
    return names;
}

AffineMap helmertMap(const HelmertParameters& p, double epoch, Eigen::Index size)
{
    if (size != 3 && size != 6) {
        throw DataException("helmertMap: the state vector must have size 3 or 6.");
    }
    const double    dt = epoch - p.epoch;
    Eigen::Matrix3d m  = scaleRotation(p.scale + p.scaleRate * dt,
                                       p.rotation + p.rotationRate * dt);
    m.diagonal().array() += 1.0;

    AffineMap map{Eigen::MatrixXd::Zero(size, size), Eigen::VectorXd::Zero(size)};
    map.matrix.topLeftCorner<3, 3>() = m;
    map.offset.head<3>()             = p.translation + p.translationRate * dt;
    if (size == 6) {
        // Time derivative of the position: the rates act on the position itself.
        map.matrix.block<3, 3>(3, 0)     = scaleRotation(p.scaleRate, p.rotationRate);
        map.matrix.bottomRightCorner<3, 3>() = m;
        map.offset.tail<3>()             = p.translationRate;
    }
    return map;
}

FrameTransform::FrameTransform(ReferenceFrame input, ReferenceFrame output,
                               double inputEpoch, double outputEpoch)
    : m_input(input)
    , m_output(output)
    , m_inputEpoch(inputEpoch)
    , m_outputEpoch(outputEpoch)
{}

AffineMap FrameTransform::map(Eigen::Index size) const
{
    const AffineMap frame = frameMap(m_input, m_output, m_outputEpoch, size);
    if (m_inputEpoch == m_outputEpoch) return frame;
    if (size != 6) {
        throw DataException("The coordinates cannot be moved from epoch "
                            + std::to_string(m_inputEpoch) + " to " + std::to_string(m_outputEpoch)
                            + ": the file has no velocities.");
    }
    AffineMap motion{Eigen::MatrixXd::Identity(6, 6), Eigen::VectorXd::Zero(6)};
    motion.matrix.block<3, 3>(0, 3).diagonal().array() = m_outputEpoch - m_inputEpoch;
    return compose(frame, motion);
}

} // namespace loki::geodesy
