#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/geodesy/referenceFrame.hpp>
#include <loki/geodesy/transformAnalyzer.hpp>
#include <loki/geodesy/transformConfigLoader.hpp>

#include <nlohmann/json.hpp>

#include <cmath>
#include <string>
#include <vector>

using namespace loki::geodesy;
using Catch::Matchers::ContainsSubstring;

namespace {

const Eigen::Vector3d POINT(3979316.0, 1050312.0, 4857067.0);

Eigen::VectorXd apply(const FrameTransform& frame, const Eigen::VectorXd& x)
{
    const AffineMap m = frame.map(x.size());
    return m.matrix * x + m.offset;
}

Eigen::VectorXd state(const Eigen::Vector3d& position, const Eigen::Vector3d& velocity)
{
    Eigen::VectorXd s(6);
    s << position, velocity;
    return s;
}

loki::TransformAppConfig config(const std::string& system)
{
    loki::TransformAppConfig cfg;
    cfg.transform.input.coordSystem = system;
    cfg.transform.outputSystem      = system;
    cfg.transform.utm.zone          = 33;
    cfg.transform.enuOrigin         = {49.9, 14.8, 500.0};
    cfg.transform.frame             = {"ITRF2020", "ETRF2000", 2024.2, 2024.2};
    return cfg;
}

} // namespace

TEST_CASE("frame: coordinates agree with PROJ", "[geodesy][frame]")
{
    struct Reference { std::string from, to; double epoch; Eigen::Vector3d result; };
    // PROJ 9.8.1, EPSG transformations between the geocentric systems.
    const std::vector<Reference> references{
        {"ITRF2020", "ETRF2000", 2024.2, {3979316.61581, 1050311.45025, 4857066.59977}},
        {"ETRF2000", "ITRF2014", 2010.5, {3979315.60181, 1050312.31498, 4857067.25886}},
        {"ITRF2005", "ITRF2020", 2005.0, {3979315.99891, 1050311.99853, 4857067.00070}},
        {"ITRF2014", "ETRF2020", 2018.0, {3979316.46868, 1050311.52163, 4857066.72237}},
    };
    for (const Reference& r : references) {
        INFO(r.from << " -> " << r.to);
        const FrameTransform frame(referenceFrameFromString(r.from),
                                   referenceFrameFromString(r.to), r.epoch, r.epoch);
        CHECK((apply(frame, POINT) - r.result).cwiseAbs().maxCoeff() < 2.0e-5);
    }
}

TEST_CASE("frame: there and back for every pair", "[geodesy][frame]")
{
    const Eigen::VectorXd x = state(POINT, {-0.016, 0.017, 0.010});
    for (const std::string& a : referenceFrameNames()) {
        for (const std::string& b : referenceFrameNames()) {
            INFO(a << " <-> " << b);
            const ReferenceFrame  fa = referenceFrameFromString(a);
            const ReferenceFrame  fb = referenceFrameFromString(b);
            const Eigen::VectorXd y  = apply({fa, fb, 2010.0, 2024.0}, x);
            CHECK((apply({fb, fa, 2024.0, 2010.0}, y) - x).cwiseAbs().maxCoeff() < 1.0e-7);
        }
    }
}

TEST_CASE("frame: velocity is the change of the position in the output frame", "[geodesy][frame]")
{
    const Eigen::Vector3d v(-0.016, 0.017, 0.010);
    const auto at = [&](double epoch) {
        return apply({ReferenceFrame::ITRF2014, ReferenceFrame::ETRF2000, 2010.0, epoch},
                     state(POINT, v));
    };
    const Eigen::VectorXd a = at(2015.0);
    const Eigen::VectorXd b = at(2025.0);
    CHECK((0.1 * (b - a).head<3>() - a.tail<3>()).norm() < 1.0e-7);
    // A point of the stable European plate nearly stands still in ETRF.
    CHECK(a.tail<3>().norm() < 2.0e-3);
}

TEST_CASE("frame: another epoch needs a velocity", "[geodesy][frame]")
{
    const FrameTransform frame(ReferenceFrame::ITRF2020, ReferenceFrame::ITRF2020, 2010.0, 2020.0);
    CHECK_THROWS_WITH(frame.map(3), ContainsSubstring("no velocities"));
    const Eigen::VectorXd moved = apply(frame, state(POINT, {0.01, 0.02, -0.03}));
    CHECK((moved.head<3>() - POINT - Eigen::Vector3d(0.1, 0.2, -0.3)).norm() < 1.0e-8);
    CHECK_THROWS_AS(referenceFrameFromString("ITRF1900"), loki::ConfigException);
}

TEST_CASE("frame: shift and simulation in every system", "[geodesy][frame]")
{
    loki::io::GeodesyLoadResult ecef;
    ecef.positions.push_back(POINT);
    Eigen::Matrix3d c;
    c << 9.0, 1.8, 6.0,
         1.8, 4.0, -2.0,
         6.0, -2.0, 25.0;
    ecef.covariances.push_back(c * 1.0e-6);

    Eigen::Vector3d first = Eigen::Vector3d::Zero();
    for (const std::string system : {"ecef", "geod", "sphere", "utm", "laea", "enu"}) {
        INFO(system);
        auto toSystem = config(system);
        toSystem.transform.input.coordSystem = "ecef";
        toSystem.transform.frame             = {};
        const auto start = TransformAnalyzer(toSystem).convert(ecef).points[0];

        loki::io::GeodesyLoadResult in;
        in.positions.push_back(start.outputPosition);
        in.covariances.push_back(start.outputCovariance);
        const TransformResult r = TransformAnalyzer(config(system)).convert(in);
        CHECK(r.checksFailed == 0);
        REQUIRE(r.points[0].frameShift);
        if (system == "ecef") first = *r.points[0].frameShift;
        CHECK((*r.points[0].frameShift - first).norm() < 1.0e-6);
    }
    // In 2024 ETRF2000 lies about 0.9 m south-west of ITRF2020 in central Europe.
    CHECK(first(0) < -0.6);
    CHECK(first(1) < -0.4);
    CHECK(first.head<2>().norm() > 0.8);
    CHECK(first.head<2>().norm() < 1.0);
    CHECK(std::abs(first(2)) < 0.1);
}

TEST_CASE("frame: settings of the config", "[geodesy][frame]")
{
    using loki::TransformConfigLoader;
    nlohmann::json j = {{"input", {{"file", "a.csv"}}},
                        {"frame", {{"input", "ITRF2020"}, {"output", "ETRF2000"},
                                   {"epoch", 2024.2}}}};
    CHECK(TransformConfigLoader::parse(j).frame.outputEpoch == 2024.2);

    j["frame"]["output_epoch"] = 2010.0;
    CHECK_THROWS_WITH(TransformConfigLoader::parse(j), ContainsSubstring("velocities"));
    j["input"]["state_size"] = 6;
    CHECK(TransformConfigLoader::parse(j).frame.outputEpoch == 2010.0);

    j["frame"]["epoch"] = 60384.0;                      // a modified Julian date
    CHECK_THROWS_WITH(TransformConfigLoader::parse(j), ContainsSubstring("decimal years"));
    j["frame"] = {{"input", "ITRF2020"}, {"epoch", 2024.2}};
    CHECK_THROWS_WITH(TransformConfigLoader::parse(j), ContainsSubstring("both"));
    j["frame"] = {{"input", "ITRF88"}, {"output", "ETRF2000"}, {"epoch", 2024.2}};
    CHECK_THROWS_WITH(TransformConfigLoader::parse(j), ContainsSubstring("ITRF2020"));
    j["frame"] = {{"input", "none"}, {"output", "none"}, {"epoch", 0.0}};
    CHECK_NOTHROW(TransformConfigLoader::parse(j));
}
