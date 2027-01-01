#include <loki/geodesy/crustLoadLoader.hpp>

#include "areaTable.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>

#include <utility>

using namespace loki;

namespace loki::geodesy {

CrustLoadData loadCrustLoads(const DeformationAppConfig& cfg)
{
    const CrustLoadConfig&      c         = cfg.deformation.load;
    const char                  delimiter = c.delimiter[0];
    const std::filesystem::path input     = cfg.workspace / "INPUT";
    CrustLoadData               out;
    out.geodetic = c.coordinates == "geodetic";
    out.dataset  = std::filesystem::path(c.file).stem().string();
    for (NamedArea& area : readAreas(input / c.file, delimiter, {"the height", "the density"}, out.geodetic)) {
        if (!area.values.has(0)) throw DataException("The load '" + area.name + "' has no height.");
        const double height  = area.values.number(0, "the height");
        const double density = area.values.has(1) ? area.values.number(1, "the density") : c.density;
        if (!(density > 0.0)) throw DataException("The density of '" + area.name + "' must be positive.");
        out.loads.push_back({area.name, std::move(area.vertices), height * density});
    }
    if (!c.pointsFile.empty()) {
        NamedPoints p = readPoints(input / c.pointsFile, delimiter, out.geodetic);
        out.ids    = std::move(p.ids);
        out.points = std::move(p.points);
    }
    if (!c.crustFile.empty()) out.earth = loadCrust(input / c.crustFile, delimiter);
    LOKI_INFO("CrustLoadLoader: " + std::to_string(out.loads.size()) + " loads, "
              + std::to_string(out.ids.size()) + " points");
    return out;
}

} // namespace loki::geodesy
