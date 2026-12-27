#include "loki/geodesy/transformConfigLoader.hpp"

#include "geodesyJson.hpp"

#include "loki/core/configLoader.hpp"
#include "loki/core/exceptions.hpp"
#include "loki/geodesy/referenceFrame.hpp"

#include <string>
#include <vector>

using namespace loki;

namespace loki {

namespace {

constexpr int MIN_SAMPLES = 100;
constexpr int UTM_ZONES   = 60;

// Epochs outside are typing errors or a modified Julian date.
constexpr double MIN_EPOCH = 1980.0;
constexpr double MAX_EPOCH = 2100.0;

/// Section "frame"; the state size must be known already.
void parseFrame(const nlohmann::json& j, TransformConfig& cfg)
{
    if (!j.contains("frame")) return;
    const nlohmann::json& f = j["frame"];
    cfg.frame.input       = f.value("input", cfg.frame.input);
    cfg.frame.output      = f.value("output", cfg.frame.output);
    cfg.frame.epoch       = f.value("epoch", cfg.frame.epoch);
    cfg.frame.outputEpoch = f.value("output_epoch", cfg.frame.outputEpoch);

    std::vector<std::string> names = geodesy::referenceFrameNames();
    names.insert(names.begin(), "none");
    geodesyjson::requireOneOf("transform.frame.input", cfg.frame.input, names);
    geodesyjson::requireOneOf("transform.frame.output", cfg.frame.output, names);
    if ((cfg.frame.input == "none") != (cfg.frame.output == "none")) {
        throw ConfigException("ConfigLoader: transform.frame needs both input and output, or "
                              "\"none\" in both.");
    }
    if (cfg.frame.input == "none") return;

    if (cfg.frame.outputEpoch == 0.0) cfg.frame.outputEpoch = cfg.frame.epoch;
    for (const double epoch : {cfg.frame.epoch, cfg.frame.outputEpoch}) {
        if (!(epoch >= MIN_EPOCH && epoch <= MAX_EPOCH)) {
            throw ConfigException("ConfigLoader: transform.frame.epoch and output_epoch must be "
                                  "decimal years 1980 - 2100, e.g. 2024.2.");
        }
    }
    if (cfg.frame.epoch != cfg.frame.outputEpoch && cfg.input.stateSize != 6) {
        throw ConfigException("ConfigLoader: transform.frame.output_epoch differs from epoch: the "
                              "points need velocities (input.state_size = 6).");
    }
}

/// Sections "utm", "laea" and "lcc". Their geometry is checked by MapProjection.
void parseProjections(const nlohmann::json& j, TransformConfig& cfg)
{
    if (j.contains("utm")) {
        const nlohmann::json& u = j["utm"];
        cfg.utm.zone       = u.value("zone", cfg.utm.zone);
        cfg.utm.hemisphere = u.value("hemisphere", cfg.utm.hemisphere);
    }
    if (cfg.utm.zone < 0 || cfg.utm.zone > UTM_ZONES) {
        throw ConfigException("ConfigLoader: transform.utm.zone must be 1 - 60, or 0 for the zone "
                              "of the first point.");
    }
    geodesyjson::requireOneOf("transform.utm.hemisphere", cfg.utm.hemisphere, {"north", "south"});
    if (cfg.input.coordSystem == "utm" && cfg.utm.zone == 0) {
        throw ConfigException("ConfigLoader: transform.utm.zone is required for points in UTM.");
    }
    if (j.contains("laea")) {
        const nlohmann::json& p = j["laea"];
        cfg.laea.lat0          = p.value("lat_0", cfg.laea.lat0);
        cfg.laea.lon0          = p.value("lon_0", cfg.laea.lon0);
        cfg.laea.falseEasting  = p.value("false_easting", cfg.laea.falseEasting);
        cfg.laea.falseNorthing = p.value("false_northing", cfg.laea.falseNorthing);
    }
    if (j.contains("lcc")) {
        const nlohmann::json& p = j["lcc"];
        cfg.lcc.lat1          = p.value("lat_1", cfg.lcc.lat1);
        cfg.lcc.lat2          = p.value("lat_2", cfg.lcc.lat2);
        cfg.lcc.lat0          = p.value("lat_0", cfg.lcc.lat0);
        cfg.lcc.lon0          = p.value("lon_0", cfg.lcc.lon0);
        cfg.lcc.falseEasting  = p.value("false_easting", cfg.lcc.falseEasting);
        cfg.lcc.falseNorthing = p.value("false_northing", cfg.lcc.falseNorthing);
    }
}

/// Sections "jtsk" and "height"; the systems and the frame must be known already.
void parseNational(const nlohmann::json& j, TransformConfig& cfg)
{
    if (j.contains("jtsk")) {
        const nlohmann::json& s = j["jtsk"];
        cfg.jtsk.realisation = s.value("realisation", cfg.jtsk.realisation);
        cfg.jtsk.axes        = s.value("axes", cfg.jtsk.axes);
    }
    if (j.contains("height")) {
        const nlohmann::json& h = j["height"];
        cfg.height.input  = h.value("input", cfg.height.input);
        cfg.height.output = h.value("output", cfg.height.output);
    }
    geodesyjson::requireOneOf("transform.jtsk.realisation", cfg.jtsk.realisation,
                              {"sk", "sk_jtsk03", "cz"});
    geodesyjson::requireOneOf("transform.jtsk.axes", cfg.jtsk.axes, {"yx", "en"});

    const auto check = [&](const std::string& side, const std::string& system,
                           const std::string& height, const std::string& frame) {
        geodesyjson::requireOneOf("transform.height." + side, height,
                                  {"ellipsoidal", "bpv_sk", "bpv_cz", "evrf2007_sk"});
        const bool national = height != "ellipsoidal";
        if (national && (system == "ecef" || system == "sphere" || system == "enu")) {
            throw ConfigException("ConfigLoader: transform.height." + side + " '" + height
                                  + "' cannot be used with the system '" + system
                                  + "', only with geod, utm, laea, lcc and jtsk.");
        }
        if (!national && system != "jtsk") return;
        if (cfg.ellipsoid != "GRS80" && cfg.ellipsoid != "GRS-80" && cfg.ellipsoid != "WGS84"
            && cfg.ellipsoid != "WGS-84") {
            throw ConfigException("ConfigLoader: S-JTSK and national heights are connected to "
                                  "ETRS89, transform.ellipsoid must be GRS80 or WGS84.");
        }
        if (frame != "none" && frame != "ETRF2000") {
            throw ConfigException("ConfigLoader: S-JTSK and national heights are connected to "
                                  "ETRF2000, transform.frame." + side + " must be ETRF2000.");
        }
    };
    check("input", cfg.input.coordSystem, cfg.height.input, cfg.frame.input);
    check("output", cfg.outputSystem, cfg.height.output, cfg.frame.output);
}

} // namespace

TransformAppConfig TransformConfigLoader::load(const std::filesystem::path& jsonPath)
{
    TransformAppConfig cfg;
    const nlohmann::json j = ConfigLoader::loadBase(jsonPath, cfg);
    cfg.transform = parse(j.value("transform", nlohmann::json::object()));
    return cfg;
}

TransformConfig TransformConfigLoader::parse(const nlohmann::json& j)
{
    using namespace geodesyjson;
    TransformConfig cfg;

    if (!j.contains("input")) {
        throw ConfigException("ConfigLoader: transform.input section is required.");
    }
    const nlohmann::json& in = j["input"];
    cfg.input.file           = in.value("file", "");
    cfg.input.delimiter      = in.value("delimiter", cfg.input.delimiter);
    cfg.input.coordSystem    = in.value("coord_system", cfg.input.coordSystem);
    cfg.input.accuracyFormat = in.value("accuracy_format", cfg.input.accuracyFormat);
    cfg.lengthUnit           = in.value("length_unit", cfg.lengthUnit);
    cfg.angleUnit            = in.value("angle_unit", cfg.angleUnit);
    cfg.input.stateSize      = in.value("state_size", cfg.input.stateSize);
    if (cfg.input.stateSize != 3 && cfg.input.stateSize != 6) {
        throw ConfigException("ConfigLoader: transform.input.state_size must be 3 or 6, got "
                              + std::to_string(cfg.input.stateSize) + ".");
    }
    if (cfg.input.file.empty()) {
        throw ConfigException("ConfigLoader: transform.input.file must not be empty.");
    }
    requireSystemOrProjection("transform.input.coord_system", cfg.input.coordSystem);
    requireOneOf("transform.input.accuracy_format", cfg.input.accuracyFormat,
                 {"covariance", "sigma_correlation"});
    requireOneOf("transform.input.length_unit", cfg.lengthUnit, {"m", "cm", "mm"});
    requireOneOf("transform.input.angle_unit", cfg.angleUnit, {"deg", "arcsec", "length"});

    cfg.outputSystem = j.value("output_system", cfg.outputSystem);
    requireSystemOrProjection("transform.output_system", cfg.outputSystem);
    parseFrame(j, cfg);
    parseProjections(j, cfg);
    cfg.ellipsoid = j.value("ellipsoid", cfg.ellipsoid);
    requireEllipsoid("transform.ellipsoid", cfg.ellipsoid);
    parseNational(j, cfg);
    cfg.refBody = j.value("ref_body", cfg.refBody);
    requireOneOf("transform.ref_body", cfg.refBody, {"ellipsoid", "sphere"});

    if (j.contains("enu_origin")) {
        cfg.enuOrigin = parseEnuOrigin("transform.enu_origin", j["enu_origin"]);
    } else if (cfg.outputSystem == "enu" || cfg.input.coordSystem == "enu") {
        throw ConfigException("ConfigLoader: transform.enu_origin is required for the ENU system.");
    }

    cfg.confidenceLevel = j.value("confidence_level", cfg.confidenceLevel);
    if (!(cfg.confidenceLevel > 0.0 && cfg.confidenceLevel < 1.0)) {
        throw ConfigException("ConfigLoader: transform.confidence_level must be in (0, 1).");
    }

    if (j.contains("monte_carlo")) {
        const nlohmann::json& mc = j["monte_carlo"];
        cfg.mcPoints       = mc.value("points", cfg.mcPoints);
        cfg.mcSamples      = mc.value("samples", cfg.mcSamples);
        cfg.mcSeed         = mc.value("seed", cfg.mcSeed);
        cfg.mcSignificance = mc.value("significance", cfg.mcSignificance);
    }
    if (cfg.mcSamples < MIN_SAMPLES) {
        throw ConfigException("ConfigLoader: transform.monte_carlo.samples must be >= "
                              + std::to_string(MIN_SAMPLES) + ".");
    }
    if (!(cfg.mcSignificance > 0.0 && cfg.mcSignificance < 1.0)) {
        throw ConfigException("ConfigLoader: transform.monte_carlo.significance must be in (0, 1).");
    }
    if (cfg.mcPoints < 0) {
        throw ConfigException("ConfigLoader: transform.monte_carlo.points must be >= 0.");
    }
    return cfg;
}

} // namespace loki
