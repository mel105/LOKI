#include <catch2/catch_test_macros.hpp>

#include "loki/gnss/gnssDownloader.hpp"
#include "loki/gnss/gnssProductCatalog.hpp"
#include "loki/gnss/gnssConfig.hpp"
#include "loki/core/exceptions.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>

// =============================================================================
// test_gnssDownloader.cpp
//
// Offline tests of the GNSS product catalog and downloader helpers:
// dates, file names, URLs, local lookup and path resolution. No network access.
// =============================================================================

using namespace loki;
using namespace loki::gnss;

namespace {

namespace fs = std::filesystem;

fs::path freshDir(const std::string& name)
{
    const fs::path d = fs::temp_directory_path() / name;
    fs::remove_all(d);
    fs::create_directories(d);
    return d;
}

void touch(const fs::path& p, const std::string& content = "x")
{
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f << content;
}

GnssProductCatalog gope075(const fs::path& dataDir, const std::string& id = "GOPE00CZE")
{
    return GnssProductCatalog(dataDir, "GOPE", id, ProductDate::fromYearDoy(2024, 75),
                              {"COD0MGXFIN", "IGS0OPSFIN"});
}

} // namespace

TEST_CASE("ProductDate: year + DOY to calendar date and GPS week", "[gnss][download]")
{
    const auto d = ProductDate::fromYearDoy(2024, 75);
    CHECK(d.month == 3);
    CHECK(d.day == 15);
    CHECK(d.gpsWeek == 2305);
    CHECK(d.gpsDow == 5);  // Friday

    const auto iso = ProductDate::fromIsoDate("2024-03-15");
    CHECK(iso.doy == 75);
    CHECK(ProductDate::fromIsoDate("2024-12-31").doy == 366);
    CHECK(ProductDate::fromIsoDate("2024-03-17").gpsWeek == 2306);  // Sunday starts a week
    CHECK(ProductDate::fromIsoDate("2024-03-17").gpsDow == 0);

    CHECK_THROWS_AS(ProductDate::fromYearDoy(2023, 366), ConfigException);
    CHECK_THROWS_AS(ProductDate::fromYearDoy(0, 75), ConfigException);
    CHECK_THROWS_AS(ProductDate::fromIsoDate("2024-02-30"), ConfigException);
    CHECK_THROWS_AS(ProductDate::fromIsoDate("15.3.2024"), ConfigException);
}

TEST_CASE("GnssProductCatalog: file names, directories and URLs", "[gnss][download]")
{
    const fs::path data = "/data";
    const auto cat = gope075(data);

    const auto obs = cat.requests(GnssProduct::OBS).front();
    CHECK(obs.destDir == data / "obs" / "2024" / "075" / "gope");
    REQUIRE_FALSE(obs.candidates.empty());
    CHECK(obs.candidates.front().fileName == "GOPE00CZE_R_20240750000_01D_30S_MO.crx.gz");

    const auto nav = cat.requests(GnssProduct::NAV).front();
    CHECK(nav.destDir == data / "nav" / "2024" / "075");
    CHECK(nav.candidates.front().url
          == "https://igs.bkg.bund.de/root_ftp/IGS/BRDC/2024/075/"
             "BRDC00IGS_R_20240750000_01D_MN.rnx.gz");

    // Another server goes second when the first one does not answer.
    const auto fromSopac = [](const ProductRequest& r) {
        return std::any_of(r.candidates.begin(), r.candidates.end(), [&r](const auto& c) {
            return c.url == "https://garner.ucsd.edu/pub/rinex/2024/075/" + r.candidates.front().fileName;
        });
    };
    CHECK(fromSopac(obs));
    CHECK(fromSopac(nav));
    CHECK(cat.obsListingUrls().back() == "https://garner.ucsd.edu/pub/rinex/2024/075/");

    const auto sp3 = cat.requests(GnssProduct::SP3).front();
    CHECK(sp3.candidates.front().fileName == "COD0MGXFIN_20240750000_01D_05M_ORB.SP3.gz");
    bool hasIgs = false;
    for (const auto& c : sp3.candidates) {
        if (c.tag == "IGS0OPSFIN") {
            hasIgs = true;
            CHECK(c.fileName == "IGS0OPSFIN_20240750000_01D_15M_ORB.SP3.gz");
        }
    }
    CHECK(hasIgs);
    CHECK(cat.requests(GnssProduct::CLK).front().candidates.front().fileName
          == "COD0MGXFIN_20240750000_01D_30S_CLK.CLK.gz");

    const auto osb = cat.requests(GnssProduct::OSB).front();
    CHECK(osb.destDir == data / "bias");
    CHECK(osb.candidates.front().fileName == "COD0MGXFIN_20240750000_01D_01D_OSB.BIA.gz");

    CHECK(osb.candidates.front().url
          == "https://www.aiub.unibe.ch/download/CODE_MGEX/CODE/2024/"
             "COD0MGXFIN_20240750000_01D_01D_OSB.BIA.gz");
    CHECK(osb.candidates.back().fileName == "COD0OPSRAP_20240750000_01D_01D_OSB.BIA.gz");

    // CODE final (GPS, GLONASS, Galileo) from SOPAC, no login.
    const GnssProductCatalog code("/data", "GOPE", "GOPE00CZE", ProductDate::fromYearDoy(2024, 75),
                                  {"COD0OPSFIN"});
    CHECK(code.requests(GnssProduct::SP3).front().candidates.front().url
          == "https://garner.ucsd.edu/pub/products/2305/"
             "COD0OPSFIN_20240750000_01D_05M_ORB.SP3.gz");
    CHECK(code.requests(GnssProduct::CLK).front().candidates.front().url
          == "https://garner.ucsd.edu/pub/products/2305/"
             "COD0OPSFIN_20240750000_01D_30S_CLK.CLK.gz");

    const auto vmf = cat.requests(GnssProduct::VMF3);
    REQUIRE(vmf.size() == 4);
    CHECK(vmf.front().candidates.front().fileName == "VMF3_20240315.H00");
    CHECK(vmf.front().destDir == data / "vmf3" / "2024");

    const auto tro = cat.requests(GnssProduct::TRO);
    REQUIRE(tro.size() == 2);
    CHECK(tro[0].candidates.front().url == "https://igs.bkg.bund.de/root_ftp/EUREF/products/2305/"
                                           "EUR0OPSFIN_20240700000_07D_01H_TRO.TRO.gz");
    CHECK(tro[1].candidates.front().url == "https://www.aiub.unibe.ch/download/CODE/2024/"
                                           "COD0OPSFIN_20240750000_01D_01H_TRO.TRO.gz");

    CHECK(cat.requests(GnssProduct::ANTEX).front().candidates.front().fileName == "igs20.atx");
}

TEST_CASE("GnssDownloader: transfer errors name the status and the server", "[gnss][download]")
{
    CHECK(urlHost("https://urs.earthdata.nasa.gov/oauth?x=1") == "urs.earthdata.nasa.gov");
    CHECK(urlHost("https://user:pw@example.org/a") == "example.org");
    CHECK(urlHost("nonsense").empty());
    CHECK(httpErrorText(401, "h").find("HTTP 401 from h: login rejected") == 0);
    CHECK(httpErrorText(404, "h").find("HTTP 404 from h: file not found") == 0);
    CHECK(httpErrorText(500, "h") == "HTTP 500 from h");
}

TEST_CASE("GnssProductCatalog: station ID handling", "[gnss][download]")
{
    const auto unknown = gope075("/data", "");
    CHECK(unknown.stationId().empty());
    CHECK(unknown.requests(GnssProduct::OBS).front().candidates.empty());

    const GnssProductCatalog nine("/data", "GOPE00CZE", "", ProductDate::fromYearDoy(2024, 75),
                                  {"IGS0OPSFIN"});
    CHECK(nine.stationId() == "GOPE00CZE");
    CHECK(nine.station4() == "GOPE");

    CHECK_THROWS_AS(gope075("/data", "WTZR00DEU"), ConfigException);
    CHECK_THROWS_AS(GnssProductCatalog("/data", "GOPE", "", ProductDate::fromYearDoy(2024, 75),
                                       {"XYZ"}),
                    ConfigException);
}

TEST_CASE("findStationIdInListing: picks the daily 30 s file", "[gnss][download]")
{
    const std::string html =
        "<a href=\"GOET00DEU_R_20240750000_01D_30S_MO.crx.gz\">"
        "<a href=\"GOPE00CZE_R_20240750000_01D_MN.rnx.gz\">"
        "<a href=\"GOPE00CZE_R_20240750000_01D_30S_MO.crx.gz\">";
    const auto d = ProductDate::fromYearDoy(2024, 75);
    CHECK(findStationIdInListing(html, "GOPE", d) == "GOPE00CZE");
    CHECK(findStationIdInListing(html, "WTZR", d).empty());
    CHECK(findStationIdInListing(html, "GOPE", ProductDate::fromYearDoy(2024, 76)).empty());
}

TEST_CASE("checkDownloadedFile: rejects HTML and broken gzip", "[gnss][download]")
{
    const fs::path dir = freshDir("loki_test_download_check");
    std::string err;

    touch(dir / "ok.rnx.gz", std::string("\x1f\x8b\x08\x00", 4));
    CHECK(checkDownloadedFile(dir / "ok.rnx.gz", err));

    touch(dir / "login.rnx.gz", "<!DOCTYPE html><html>Earthdata Login</html>");
    CHECK_FALSE(checkDownloadedFile(dir / "login.rnx.gz", err));

    touch(dir / "igs20.atx", "     1.4            M                   ANTEX VERSION / SYST");
    CHECK(checkDownloadedFile(dir / "igs20.atx", err));

    touch(dir / "page.atx", "  <html><body>404</body></html>");
    CHECK_FALSE(checkDownloadedFile(dir / "page.atx", err));

    touch(dir / "empty.atx", "");
    CHECK_FALSE(checkDownloadedFile(dir / "empty.atx", err));

    fs::remove_all(dir);
}

TEST_CASE("resolveProductPaths: fills empty paths, pairs SP3 with CLK", "[gnss][download]")
{
    const fs::path data = freshDir("loki_test_download_resolve");
    // Only IGS final has both SP3 and CLK; CODE has SP3 only.
    touch(data / "sp3/2024/075/COD0MGXFIN_20240750000_01D_05M_ORB.SP3.gz");
    touch(data / "sp3/2024/075/IGS0OPSFIN_20240750000_01D_15M_ORB.SP3.gz");
    touch(data / "clk/2024/075/IGS0OPSFIN_20240750000_01D_30S_CLK.CLK.gz");
    touch(data / "nav/2024/075/BRDC00IGS_R_20240750000_01D_MN.rnx.gz");
    touch(data / "obs/2024/075/gope/GOPE00CZE_R_20240750000_01D_30S_MO.crx.gz");
    touch(data / "antex/igs20.atx");

    GnssConfig cfg;
    cfg.task             = "ppp";
    cfg.station          = "GOPE";
    cfg.year             = 2024;
    cfg.doy              = 75;
    cfg.ppp.enabled      = true;
    cfg.ppp.antexFile    = "/custom/my.atx";  // set paths are kept
    cfg.download.dataDir = data.string();

    const auto log = resolveProductPaths(cfg);
    CHECK_FALSE(log.empty());
    CHECK(fs::path(cfg.ppp.sp3File).filename() == "IGS0OPSFIN_20240750000_01D_15M_ORB.SP3.gz");
    CHECK(fs::path(cfg.ppp.clkFile).filename() == "IGS0OPSFIN_20240750000_01D_30S_CLK.CLK.gz");
    // Station ID unknown: OBS found by scanning the station directory.
    CHECK(fs::path(cfg.obsFile).filename() == "GOPE00CZE_R_20240750000_01D_30S_MO.crx.gz");
    CHECK(fs::path(cfg.navFile).filename() == "BRDC00IGS_R_20240750000_01D_MN.rnx.gz");
    CHECK(cfg.ppp.antexFile == "/custom/my.atx");
    CHECK(cfg.ppp.osbFile.empty());

    fs::remove_all(data);
}

TEST_CASE("GnssDownloader: dry run with existing files downloads nothing", "[gnss][download]")
{
    const fs::path data = freshDir("loki_test_download_dry");
    touch(data / "nav/2024/075/BRDC00IGS_R_20240750000_01D_MN.rnx.gz");

    GnssConfig cfg;
    cfg.task              = "spp";
    cfg.station           = "GOPE00CZE";
    cfg.year              = 2024;
    cfg.doy               = 75;
    cfg.download.dataDir  = data.string();
    cfg.download.products = {"nav"};

    GnssDownloader dl(cfg);
    const auto out = dl.run(true);
    REQUIRE(out.size() == 1);
    CHECK(out.front().status == DownloadOutcome::Status::EXISTING);

    cfg.download.products = {"nav", "sp3", "clk"};
    GnssDownloader dl2(cfg);
    const auto out2 = dl2.run(true);
    REQUIRE(out2.size() == 3);
    CHECK(out2[1].status == DownloadOutcome::Status::PLANNED);
    CHECK(out2[1].file.filename() == "COD0MGXFIN_20240750000_01D_05M_ORB.SP3.gz");
    CHECK(out2[2].file.filename() == "COD0MGXFIN_20240750000_01D_30S_CLK.CLK.gz");

    cfg.download.products = {"bogus"};
    CHECK_THROWS_AS(GnssDownloader(cfg), ConfigException);

    fs::remove_all(data);
}
