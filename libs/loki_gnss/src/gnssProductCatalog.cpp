#include <loki/gnss/gnssProductCatalog.hpp>

#include <loki/core/exceptions.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <regex>
#include <system_error>

using namespace loki;

namespace loki::gnss {

namespace {

// -- Remote archives ----------------------------------------------------------
// BKG mirrors IGS and EUREF data over HTTPS without login.
constexpr const char* BKG_ROOT   = "https://igs.bkg.bund.de/root_ftp";
// EUREF/EPN central bureau, anonymous FTP.
constexpr const char* EPN_ROOT   = "ftp://epncb.oma.be/pub/obs";
// CODE Bern, HTTPS without login (MGEX products). The FTP server ended in June 2026.
constexpr const char* CODE_MGEX  = "https://www.aiub.unibe.ch/download/CODE_MGEX/CODE";
constexpr const char* CODE_ROOT  = "https://www.aiub.unibe.ch/download/CODE";
// SOPAC / CSRC San Diego (IGS global data centre), HTTPS without login.
constexpr const char* SOPAC_ROOT = "https://garner.ucsd.edu/pub/products";
/// Daily files of the same names as at BKG, for days when BKG does not answer.
constexpr const char* SOPAC_RINEX = "https://garner.ucsd.edu/pub/rinex";
// NASA CDDIS, HTTPS with NASA Earthdata login (~/.netrc).
constexpr const char* CDDIS_ROOT = "https://cddis.nasa.gov/archive/gnss";
// IGS antenna model.
constexpr const char* IGS_ANTEX  = "https://files.igs.org/pub/station/general/igs20.atx";
// TU Wien VMF3 grids (operational, then forecast).
constexpr const char* VMF3_OP    = "https://vmf.geo.tuwien.ac.at/trop_products/GRID/1x1/VMF3/VMF3_OP";
constexpr const char* VMF3_FC    = "https://vmf.geo.tuwien.ac.at/trop_products/GRID/1x1/VMF3/VMF3_FC";

constexpr const char* ANTEX_FILE = "igs20.atx";
constexpr const char* FAMILY_CODE_MGEX = "COD0MGXFIN";
constexpr const char* FAMILY_CODE_FINAL = "COD0OPSFIN";
constexpr const char* FAMILY_IGS_FINAL = "IGS0OPSFIN";
// CODE biases for the operational products are archived with the rapid solution.
constexpr const char* FAMILY_CODE_RAPID = "COD0OPSRAP";

constexpr int MIN_YEAR = 1994;  // first IGS products
constexpr int MAX_YEAR = 2100;
constexpr int STATION_ID_LEN = 9;
constexpr int STATION_CODE_LEN = 4;

// GPS time origin 1980-01-06 (a Sunday).
constexpr std::chrono::sys_days GPS_EPOCH{
    std::chrono::year{1980} / std::chrono::January / 6};
constexpr int DAYS_PER_WEEK = 7;

std::string pad(int value, int width)
{
    std::string s = std::to_string(value);
    if (static_cast<int>(s.size()) < width)
        s.insert(0, static_cast<std::size_t>(width) - s.size(), '0');
    return s;
}

std::string upper(std::string s)
{
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

std::string lower(std::string s)
{
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool isRegularFile(const std::filesystem::path& p)
{
    std::error_code ec;
    return std::filesystem::is_regular_file(p, ec) && std::filesystem::file_size(p, ec) > 0;
}

std::string toFwd(const std::filesystem::path& p)
{
    std::string s = p.string();
    std::replace(s.begin(), s.end(), '\\', '/');
    return s;
}

} // namespace

// =============================================================================
//  Product names
// =============================================================================

std::string productName(GnssProduct product)
{
    switch (product) {
        case GnssProduct::OBS:   return "obs";
        case GnssProduct::NAV:   return "nav";
        case GnssProduct::SP3:   return "sp3";
        case GnssProduct::CLK:   return "clk";
        case GnssProduct::OSB:   return "osb";
        case GnssProduct::ANTEX: return "antex";
        case GnssProduct::VMF3:  return "vmf3";
        case GnssProduct::TRO:   return "tro";
        case GnssProduct::ION:   return "ion";
    }
    return "unknown";
}

GnssProduct productFromName(const std::string& name)
{
    const std::string n = lower(name);
    if (n == "obs")   return GnssProduct::OBS;
    if (n == "nav")   return GnssProduct::NAV;
    if (n == "sp3")   return GnssProduct::SP3;
    if (n == "clk")   return GnssProduct::CLK;
    if (n == "osb" || n == "bias") return GnssProduct::OSB;
    if (n == "antex") return GnssProduct::ANTEX;
    if (n == "vmf3")  return GnssProduct::VMF3;
    if (n == "tro")   return GnssProduct::TRO;
    if (n == "ion" || n == "ionex") return GnssProduct::ION;
    throw ConfigException("GNSS download: unknown product '" + name
                          + "'. Valid: obs, nav, sp3, clk, osb, antex, vmf3, tro, ion.");
}

std::vector<GnssProduct> productsForTask(const std::string& task)
{
    if (task == "parse" || task == "spp" || task == "kinematic_spp")
        return {GnssProduct::OBS, GnssProduct::NAV};
    return {GnssProduct::OBS, GnssProduct::NAV, GnssProduct::SP3,
            GnssProduct::CLK, GnssProduct::OSB, GnssProduct::ANTEX};
}

bool needsIonexMaps(const GnssConfig& cfg)
{
    return cfg.spp.enabled && cfg.corrections.ionosphere == "ionex" && cfg.corrections.ionexFiles.empty();
}

// =============================================================================
//  ProductDate
// =============================================================================

ProductDate ProductDate::fromYearDoy(int year, int doy)
{
    using namespace std::chrono;
    if (year < MIN_YEAR || year > MAX_YEAR)
        throw ConfigException("GNSS download: gnss.year must be in ["
                              + std::to_string(MIN_YEAR) + ", " + std::to_string(MAX_YEAR)
                              + "], got " + std::to_string(year) + ".");
    const int daysInYear = std::chrono::year{year}.is_leap() ? 366 : 365;
    if (doy < 1 || doy > daysInYear)
        throw ConfigException("GNSS download: gnss.doy must be in [1, "
                              + std::to_string(daysInYear) + "], got "
                              + std::to_string(doy) + ".");

    const sys_days day = sys_days{std::chrono::year{year} / January / 1} + days{doy - 1};
    const year_month_day ymd{day};
    const int sinceGps = static_cast<int>((day - GPS_EPOCH).count());

    ProductDate d;
    d.year    = year;
    d.doy     = doy;
    d.month   = static_cast<int>(static_cast<unsigned>(ymd.month()));
    d.day     = static_cast<int>(static_cast<unsigned>(ymd.day()));
    d.gpsWeek = sinceGps / DAYS_PER_WEEK;
    d.gpsDow  = sinceGps % DAYS_PER_WEEK;
    return d;
}

long long ProductDate::gpsDayNumber(int gpsWeek, double sow)
{
    constexpr double SECONDS_PER_DAY = 86400.0;
    return static_cast<long long>(gpsWeek) * DAYS_PER_WEEK
         + static_cast<long long>(std::floor(sow / SECONDS_PER_DAY));
}

ProductDate ProductDate::fromGpsDayNumber(long long dayNumber)
{
    using namespace std::chrono;
    const sys_days day = GPS_EPOCH + days{dayNumber};
    const year_month_day ymd{day};
    const sys_days jan1{ymd.year() / January / 1};
    return fromYearDoy(static_cast<int>(ymd.year()),
                       static_cast<int>((day - jan1).count()) + 1);
}

ProductDate ProductDate::fromIsoDate(const std::string& iso)
{
    using namespace std::chrono;
    static const std::regex RE(R"(^(\d{4})-(\d{2})-(\d{2})$)");
    std::smatch m;
    if (!std::regex_match(iso, m, RE))
        throw ConfigException("GNSS download: date must be YYYY-MM-DD, got '" + iso + "'.");
    const int y  = std::stoi(m[1].str());
    const int mo = std::stoi(m[2].str());
    const int dd = std::stoi(m[3].str());
    const year_month_day ymd{std::chrono::year{y},
                             std::chrono::month{static_cast<unsigned>(mo)},
                             std::chrono::day{static_cast<unsigned>(dd)}};
    if (!ymd.ok())
        throw ConfigException("GNSS download: invalid date '" + iso + "'.");
    const sys_days jan1{std::chrono::year{y} / January / 1};
    const int doy = static_cast<int>((sys_days{ymd} - jan1).count()) + 1;
    return fromYearDoy(y, doy);
}

// =============================================================================
//  GnssProductCatalog
// =============================================================================

GnssProductCatalog::GnssProductCatalog(std::filesystem::path    dataDir,
                                       const std::string&       station,
                                       std::string              stationId,
                                       ProductDate              date,
                                       std::vector<std::string> orbitProducts)
    : m_dataDir(std::move(dataDir))
    , m_stationId(upper(std::move(stationId)))
    , m_date(date)
    , m_orbitProducts(std::move(orbitProducts))
{
    if (station.size() < static_cast<std::size_t>(STATION_CODE_LEN))
        throw ConfigException("GNSS download: gnss.station must have at least 4 characters, got '"
                              + station + "'.");
    m_station4 = upper(station.substr(0, STATION_CODE_LEN));
    if (m_stationId.empty() && station.size() == static_cast<std::size_t>(STATION_ID_LEN))
        m_stationId = upper(station);
    if (!m_stationId.empty())
        setStationId(m_stationId);

    for (const auto& fam : m_orbitProducts) {
        if (fam != FAMILY_CODE_MGEX && fam != FAMILY_CODE_FINAL && fam != FAMILY_IGS_FINAL)
            throw ConfigException("GNSS download: unknown orbit product '" + fam
                                  + "'. Valid: COD0MGXFIN, COD0OPSFIN, IGS0OPSFIN.");
    }
    if (m_orbitProducts.empty())
        throw ConfigException("GNSS download: gnss.download.orbit_products must not be empty.");
}

void GnssProductCatalog::setStationId(const std::string& stationId)
{
    const std::string id = upper(stationId);
    if (id.size() != static_cast<std::size_t>(STATION_ID_LEN))
        throw ConfigException("GNSS download: station ID must have 9 characters, got '"
                              + stationId + "'.");
    if (id.substr(0, STATION_CODE_LEN) != m_station4)
        throw ConfigException("GNSS download: station ID '" + id
                              + "' does not match station '" + m_station4 + "'.");
    m_stationId = id;
}

std::string GnssProductCatalog::_yyyy() const { return pad(m_date.year, 4); }
std::string GnssProductCatalog::_ddd()  const { return pad(m_date.doy, 3); }
std::string GnssProductCatalog::_week() const { return pad(m_date.gpsWeek, 4); }
std::string GnssProductCatalog::_longNameDay() const { return _yyyy() + _ddd() + "0000"; }

std::vector<std::string> GnssProductCatalog::obsListingUrls() const
{
    const std::string sub = "/obs/" + _yyyy() + "/" + _ddd() + "/";
    return {std::string(BKG_ROOT) + "/IGS"   + sub,
            std::string(BKG_ROOT) + "/EUREF" + sub,
            std::string(EPN_ROOT) + "/" + _yyyy() + "/" + _ddd() + "/",
            std::string(SOPAC_RINEX) + "/" + _yyyy() + "/" + _ddd() + "/"};
}

ProductRequest GnssProductCatalog::_obs() const
{
    ProductRequest r{GnssProduct::OBS,
                     m_dataDir / "obs" / _yyyy() / _ddd() / lower(m_station4), {}};
    if (m_stationId.empty()) return r;

    const std::string yy  = _yyyy().substr(2, 2);
    const std::string sub = "/" + _yyyy() + "/" + _ddd() + "/";
    // Data source flag: R = receiver (most EPN/IGS stations), S = stream.
    for (const char* src : {"R", "S"}) {
        const std::string f = m_stationId + "_" + src + "_" + _longNameDay() + "_01D_30S_MO.crx.gz";
        // EPN CB first: its files carry the EPN-checked RINEX header.
        r.candidates.push_back({f, std::string(EPN_ROOT) + sub + f, "EPNCB"});
        r.candidates.push_back({f, std::string(BKG_ROOT) + "/EUREF/obs" + sub + f, "BKG-EUREF"});
        r.candidates.push_back({f, std::string(BKG_ROOT) + "/IGS/obs"   + sub + f, "BKG-IGS"});
        r.candidates.push_back({f, std::string(SOPAC_RINEX) + sub + f, "SOPAC"});
        r.candidates.push_back({f, std::string(CDDIS_ROOT) + "/data/daily" + sub + yy + "d/" + f,
                                "CDDIS"});
    }
    return r;
}

ProductRequest GnssProductCatalog::_nav() const
{
    ProductRequest r{GnssProduct::NAV, m_dataDir / "nav" / _yyyy() / _ddd(), {}};
    const std::string f = "BRDC00IGS_R_" + _longNameDay() + "_01D_MN.rnx.gz";
    r.candidates.push_back({f, std::string(BKG_ROOT) + "/IGS/BRDC/" + _yyyy() + "/" + _ddd() + "/" + f,
                            "BKG"});
    r.candidates.push_back({f, std::string(SOPAC_RINEX) + "/" + _yyyy() + "/" + _ddd() + "/" + f, "SOPAC"});
    r.candidates.push_back({f, std::string(CDDIS_ROOT) + "/data/daily/" + _yyyy() + "/brdc/" + f,
                            "CDDIS"});
    return r;
}

ProductRequest GnssProductCatalog::_orbit(GnssProduct product) const
{
    const bool isSp3 = (product == GnssProduct::SP3);
    ProductRequest r{product, m_dataDir / (isSp3 ? "sp3" : "clk") / _yyyy() / _ddd(), {}};

    for (const auto& fam : m_orbitProducts) {
        if (fam == FAMILY_CODE_MGEX) {
            const std::string f = std::string(FAMILY_CODE_MGEX) + "_" + _longNameDay()
                + (isSp3 ? "_01D_05M_ORB.SP3.gz" : "_01D_30S_CLK.CLK.gz");
            r.candidates.push_back({f, std::string(CODE_MGEX) + "/" + _yyyy() + "/" + f, fam});
            // CDDIS keeps long-name products in the main weekly directory; mgex is older.
            for (const char* dir : {"/products/", "/products/mgex/"})
                r.candidates.push_back({f, std::string(CDDIS_ROOT) + dir + _week() + "/" + f, fam});
        } else if (fam == FAMILY_CODE_FINAL) {
            const std::string f = std::string(FAMILY_CODE_FINAL) + "_" + _longNameDay()
                + (isSp3 ? "_01D_05M_ORB.SP3.gz" : "_01D_30S_CLK.CLK.gz");
            r.candidates.push_back({f, std::string(SOPAC_ROOT) + "/" + _week() + "/" + f, fam});
            r.candidates.push_back({f, std::string(CDDIS_ROOT) + "/products/" + _week() + "/" + f,
                                    fam});
        } else if (fam == FAMILY_IGS_FINAL) {
            const std::string f = std::string(FAMILY_IGS_FINAL) + "_" + _longNameDay()
                + (isSp3 ? "_01D_15M_ORB.SP3.gz" : "_01D_30S_CLK.CLK.gz");
            r.candidates.push_back({f, std::string(BKG_ROOT) + "/IGS/products/" + _week() + "/" + f,
                                    fam});
            r.candidates.push_back({f, std::string(CDDIS_ROOT) + "/products/" + _week() + "/" + f,
                                    fam});
        }
    }
    return r;
}

ProductRequest GnssProductCatalog::_osb() const
{
    ProductRequest r{GnssProduct::OSB, m_dataDir / "bias", {}};
    const std::string f = std::string(FAMILY_CODE_MGEX) + "_" + _longNameDay() + "_01D_01D_OSB.BIA.gz";
    r.candidates.push_back({f, std::string(CODE_MGEX) + "/" + _yyyy() + "/" + f, FAMILY_CODE_MGEX});
    for (const char* dir : {"/products/", "/products/mgex/"})
        r.candidates.push_back({f, std::string(CDDIS_ROOT) + dir + _week() + "/" + f,
                                FAMILY_CODE_MGEX});
    const std::string rapid = std::string(FAMILY_CODE_RAPID) + "_" + _longNameDay()
        + "_01D_01D_OSB.BIA.gz";
    r.candidates.push_back({rapid, std::string(SOPAC_ROOT) + "/" + _week() + "/" + rapid,
                            FAMILY_CODE_RAPID});
    r.candidates.push_back({rapid, std::string(CDDIS_ROOT) + "/products/" + _week() + "/" + rapid,
                            FAMILY_CODE_RAPID});
    return r;
}

ProductRequest GnssProductCatalog::_antex() const
{
    ProductRequest r{GnssProduct::ANTEX, m_dataDir / "antex", {}};
    r.candidates.push_back({ANTEX_FILE, IGS_ANTEX, "IGS"});
    return r;
}

std::vector<ProductRequest> GnssProductCatalog::_vmf3() const
{
    std::vector<ProductRequest> out;
    const std::string ymd = _yyyy() + pad(m_date.month, 2) + pad(m_date.day, 2);
    for (const char* hour : {"H00", "H06", "H12", "H18"}) {
        ProductRequest r{GnssProduct::VMF3, m_dataDir / "vmf3" / _yyyy(), {}};
        const std::string f = "VMF3_" + ymd + "." + hour;
        r.candidates.push_back({f, std::string(VMF3_OP) + "/" + _yyyy() + "/" + f, "OP"});
        r.candidates.push_back({f, std::string(VMF3_FC) + "/" + _yyyy() + "/" + f, "FC"});
        out.push_back(std::move(r));
    }
    return out;
}

std::vector<ProductRequest> GnssProductCatalog::_tro() const
{
    std::vector<ProductRequest> out;
    const auto add = [&](const std::string& f, const std::string& folder, const char* tag) {
        out.push_back({GnssProduct::TRO, m_dataDir / "tro" / _yyyy(), {{f, folder + "/" + f, tag}}});
    };
    // EUREF combines the analysis centres by weeks, its files start on Sunday.
    const ProductDate sunday = ProductDate::fromGpsDayNumber(static_cast<long long>(m_date.gpsWeek) * DAYS_PER_WEEK);
    add("EUR0OPSFIN_" + pad(sunday.year, 4) + pad(sunday.doy, 3) + "0000_07D_01H_TRO.TRO.gz",
        std::string(BKG_ROOT) + "/EUREF/products/" + _week(), TRO_EUREF);
    add("COD0OPSFIN_" + _longNameDay() + "_01D_01H_TRO.TRO.gz", std::string(CODE_ROOT) + "/" + _yyyy(), TRO_CODE);
    return out;
}

ProductRequest GnssProductCatalog::_ion() const
{
    ProductRequest    r{GnssProduct::ION, m_dataDir / "ionex" / _yyyy(), {}};
    const std::string f = std::string(FAMILY_CODE_FINAL) + "_" + _longNameDay() + "_01D_01H_GIM.INX.gz";
    r.candidates.push_back({f, std::string(CODE_ROOT) + "/" + _yyyy() + "/" + f, FAMILY_CODE_FINAL});
    r.candidates.push_back({f, std::string(CDDIS_ROOT) + "/products/ionex/" + _yyyy() + "/" + _ddd() + "/" + f,
                            FAMILY_CODE_FINAL});
    return r;
}

std::vector<ProductRequest> GnssProductCatalog::requests(GnssProduct product) const
{
    switch (product) {
        case GnssProduct::OBS:   return {_obs()};
        case GnssProduct::NAV:   return {_nav()};
        case GnssProduct::SP3:
        case GnssProduct::CLK:   return {_orbit(product)};
        case GnssProduct::OSB:   return {_osb()};
        case GnssProduct::ANTEX: return {_antex()};
        case GnssProduct::VMF3:  return _vmf3();
        case GnssProduct::TRO:   return _tro();
        case GnssProduct::ION:   return {_ion()};
    }
    return {};
}

std::filesystem::path GnssProductCatalog::findLocal(GnssProduct product,
                                                    const std::string& tag) const
{
    for (const auto& req : requests(product)) {
        for (const auto& c : req.candidates) {
            if (!tag.empty() && c.tag != tag) continue;
            const auto p = req.destDir / c.fileName;
            if (isRegularFile(p)) return p;
        }
    }

    // OBS without a known 9-char ID: scan the station directory.
    if (product == GnssProduct::OBS && m_stationId.empty()) {
        const auto dir = m_dataDir / "obs" / _yyyy() / _ddd() / lower(m_station4);
        std::error_code ec;
        if (!std::filesystem::is_directory(dir, ec)) return {};
        const std::regex re("^" + m_station4 + R"(\d\d[A-Z]{3}_[A-Z]_)" + _longNameDay()
                            + R"(_01D_30S_MO\.(crx|rnx)(\.gz)?$)");
        std::vector<std::filesystem::path> hits;
        for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
            if (e.is_regular_file() && std::regex_match(e.path().filename().string(), re))
                hits.push_back(e.path());
        }
        std::sort(hits.begin(), hits.end());
        if (!hits.empty()) return hits.front();
    }
    return {};
}

std::string GnssProductCatalog::findLocalOrbitFamily() const
{
    for (const auto& fam : m_orbitProducts) {
        if (!findLocal(GnssProduct::SP3, fam).empty() && !findLocal(GnssProduct::CLK, fam).empty())
            return fam;
    }
    return {};
}

// =============================================================================
//  Config helpers
// =============================================================================

GnssProductCatalog makeCatalog(const GnssConfig& cfg)
{
    const auto date = ProductDate::fromYearDoy(cfg.year, cfg.doy);
    if (!cfg.obsFile.empty())
        return GnssProductCatalog(cfg.download.dataDir, "NONE", "", date,
                                  cfg.download.orbitProducts);
    return GnssProductCatalog(cfg.download.dataDir, cfg.station, cfg.download.stationId,
                              date, cfg.download.orbitProducts);
}

std::vector<std::string> resolveProductPaths(GnssConfig& cfg,
                                             const std::vector<ProductDate>& extraDays)
{
    std::vector<std::string> log;
    cfg.extraDays.clear();
    const bool anyEmpty = cfg.navFile.empty() || cfg.obsFile.empty()
        || (cfg.ppp.enabled && (cfg.ppp.sp3File.empty() || cfg.ppp.clkFile.empty()
                                || cfg.ppp.osbFile.empty() || cfg.ppp.antexFile.empty()));
    // Configs with all paths set need no station / date (year and doy may be 0).
    if (!anyEmpty && extraDays.empty()) return log;
    const GnssProductCatalog cat = makeCatalog(cfg);

    auto fill = [&](std::string& field, const std::filesystem::path& found,
                    const std::string& key) {
        if (!field.empty() || found.empty()) return;
        field = toFwd(found);
        log.push_back(key + " = " + field);
    };

    std::vector<GnssProductCatalog> extraCats;
    for (const auto& d : extraDays) {
        GnssConfig c = cfg;
        c.year = d.year;
        c.doy  = d.doy;
        extraCats.push_back(makeCatalog(c));
    }

    // SP3 and CLK must come from the same analysis centre, on all days.
    std::string family;
    for (const auto& fam : cfg.download.orbitProducts) {
        const auto has = [&fam](const GnssProductCatalog& c) {
            return !c.findLocal(GnssProduct::SP3, fam).empty()
                && !c.findLocal(GnssProduct::CLK, fam).empty();
        };
        if (has(cat) && std::all_of(extraCats.begin(), extraCats.end(), has)) {
            family = fam;
            break;
        }
    }
    // An explicit SP3 path decides the family of the following days.
    if (!cfg.ppp.sp3File.empty()) {
        const std::string name = std::filesystem::path(cfg.ppp.sp3File).filename().string();
        for (const auto& fam : cfg.download.orbitProducts)
            if (name.rfind(fam, 0) == 0) family = fam;
    }

    fill(cfg.navFile, cat.findLocal(GnssProduct::NAV), "nav_file");
    if (cfg.obsFile.empty())
        fill(cfg.obsFile, cat.findLocal(GnssProduct::OBS), "obs_file");
    if (cfg.ppp.sp3File.empty() && cfg.ppp.clkFile.empty() && !family.empty()) {
        fill(cfg.ppp.sp3File, cat.findLocal(GnssProduct::SP3, family), "ppp.sp3_file");
        fill(cfg.ppp.clkFile, cat.findLocal(GnssProduct::CLK, family), "ppp.clk_file");
    }
    fill(cfg.ppp.osbFile,   cat.findLocal(GnssProduct::OSB),   "ppp.osb_file");
    fill(cfg.ppp.antexFile, cat.findLocal(GnssProduct::ANTEX), "ppp.antex_file");

    for (std::size_t i = 0; i < extraCats.size(); ++i) {
        const auto& c = extraCats[i];
        GnssDayInputs in;
        in.year = extraDays[i].year;
        in.doy  = extraDays[i].doy;
        const std::string day = " (" + std::to_string(in.year) + "/" + pad(in.doy, 3) + ")";
        fill(in.navFile, c.findLocal(GnssProduct::NAV), "nav_file" + day);
        if (!family.empty()) {
            fill(in.sp3File, c.findLocal(GnssProduct::SP3, family), "ppp.sp3_file" + day);
            fill(in.clkFile, c.findLocal(GnssProduct::CLK, family), "ppp.clk_file" + day);
        }
        cfg.extraDays.push_back(std::move(in));
    }
    return log;
}

} // namespace loki::gnss
