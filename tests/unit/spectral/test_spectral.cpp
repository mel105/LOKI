#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <loki/spectral/fftAnalyzer.hpp>
#include <loki/spectral/lombScargle.hpp>
#include <loki/spectral/peakDetector.hpp>
#include <loki/spectral/spectralResult.hpp>
#include <loki/core/exceptions.hpp>

#include <loki_test/synthetic.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

using namespace loki;
using namespace loki::spectral;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;

namespace {

// Index of the largest power value, skipping the DC bin.
std::size_t argmaxNonDc(const std::vector<double>& p)
{
    return static_cast<std::size_t>(
        std::distance(p.begin(), std::max_element(p.begin() + 1, p.end())));
}

} // namespace

TEST_CASE("FftAnalyzer::nextPow2", "[spectral][fft]")
{
    REQUIRE(FftAnalyzer::nextPow2(1)    == 1);
    REQUIRE(FftAnalyzer::nextPow2(5)    == 8);
    REQUIRE(FftAnalyzer::nextPow2(1024) == 1024);
    REQUIRE(FftAnalyzer::nextPow2(1025) == 2048);
}

TEST_CASE("FftAnalyzer::buildWindow: Hann is symmetric and bounded", "[spectral][fft]")
{
    const auto w = FftAnalyzer::buildWindow("hann", 64);
    REQUIRE(w.size() == 64);
    for (double v : w) {
        REQUIRE(v >= 0.0);
        REQUIRE(v <= 1.0 + 1.0e-12);
    }
    REQUIRE_THAT(w.front(), WithinAbs(0.0, 1.0e-12));
    REQUIRE_THROWS_AS(FftAnalyzer::buildWindow("no_such_window", 64), AlgorithmException);
}

TEST_CASE("FftAnalyzer: pure sinusoid gives exact frequency and amplitude", "[spectral][fft]")
{
    // 1024 daily samples, period 64 d -> exactly 16 cycles, no leakage.
    constexpr std::size_t N = 1024;
    constexpr double PERIOD = 64.0;
    constexpr double AMP    = 3.0;
    const auto y = loki::test::sine(N, 1.0, PERIOD, AMP);

    FftParams p;
    p.windowFunction = "rectangular";
    const auto r = FftAnalyzer(p, 1.0).compute(y);

    REQUIRE(r.method == "fft");
    const std::size_t k = argmaxNonDc(r.power);
    REQUIRE_THAT(r.frequencies[k], WithinAbs(1.0 / PERIOD, 1.0e-12));
    REQUIRE_THAT(r.amplitudes[k],  WithinRel(AMP, 1.0e-9));
}

TEST_CASE("FftAnalyzer: too short or bad step throws DataException", "[spectral][fft]")
{
    REQUIRE_THROWS_AS(FftAnalyzer(FftParams{}, 0.0), DataException);
    REQUIRE_THROWS_AS(FftAnalyzer(FftParams{}, 1.0).compute({1.0, 2.0, 3.0}), DataException);
}

TEST_CASE("LombScargle: finds period of a sinusoid with irregular gaps", "[spectral][ls]")
{
    constexpr std::size_t N = 2000;
    constexpr double STEP   = 0.25;   // 6-hour sampling [days]
    constexpr double PERIOD = 27.3;   // [days]
    const auto tAll = loki::test::timeAxis(N, STEP);
    const auto yAll = loki::test::add(loki::test::sine(N, STEP, PERIOD, 2.0),
                                      loki::test::whiteNoise(N, 0.3));

    // Remove every 3rd and 7th sample to make the sampling irregular.
    std::vector<double> t;
    std::vector<double> y;
    for (std::size_t i = 0; i < N; ++i) {
        if (i % 3 == 0 || i % 7 == 0) {
            continue;
        }
        t.push_back(tAll[i]);
        y.push_back(yAll[i]);
    }

    const auto r = LombScargle(LombScargleParams{}).compute(t, y);
    REQUIRE(r.method == "lomb_scargle");
    REQUIRE(r.frequencies.size() == r.power.size());
    const std::size_t k = argmaxNonDc(r.power);
    REQUIRE_THAT(1.0 / r.frequencies[k], WithinRel(PERIOD, 0.02));
    for (double pw : r.power) {
        REQUIRE(pw >= 0.0);
        REQUIRE(pw <= 1.0);
    }
}

TEST_CASE("LombScargle: input validation", "[spectral][ls]")
{
    const LombScargle ls(LombScargleParams{});
    REQUIRE_THROWS_AS(ls.compute({0.0, 1.0, 2.0}, {1.0, 2.0}), DataException);
    REQUIRE_THROWS_AS(ls.compute({0.0, 1.0, 2.0}, {1.0, 2.0, 3.0}), DataException);
    REQUIRE_THROWS_AS(ls.compute({0.0, 1.0, 2.0, 3.0, 4.0},
                                 {1.0, 1.0, 1.0, 1.0, 1.0}), DataException);
}

TEST_CASE("LombScargle::fap decreases with peak height", "[spectral][ls]")
{
    // Power as returned by compute(): zS = z * nObs is the Scargle power.
    const double noise  = LombScargle::fap(0.001, 500, 1000);   // zS = 1
    const double weak   = LombScargle::fap(0.010, 500, 1000);   // zS = 10
    const double strong = LombScargle::fap(0.050, 500, 1000);   // zS = 50
    REQUIRE(noise  > 0.99);
    REQUIRE(weak   < noise);
    REQUIRE(strong < weak);
    REQUIRE(strong < 1.0e-10);
    // 1 - (1 - exp(-10))^500
    REQUIRE_THAT(weak, WithinRel(-std::expm1(500.0 * std::log1p(-std::exp(-10.0))), 1.0e-12));
}

TEST_CASE("PeakDetector: Lomb-Scargle peak passes the default FAP threshold", "[spectral][ls][peaks]")
{
    constexpr std::size_t N = 1500;
    constexpr double STEP   = 1.0;
    constexpr double PERIOD = 30.0;
    const auto t = loki::test::timeAxis(N, STEP);
    const auto y = loki::test::add(loki::test::sine(N, STEP, PERIOD, 1.0),
                                   loki::test::whiteNoise(N, 1.0));
    auto r = LombScargle(LombScargleParams{}).compute(t, y);
    PeakDetector(PeakDetectorParams{}).detect(r);

    REQUIRE_FALSE(r.peaks.empty());
    REQUIRE_THAT(r.peaks[0].periodDays, WithinRel(PERIOD, 0.02));
    REQUIRE(r.peaks[0].fap >= 0.0);
    REQUIRE(r.peaks[0].fap < 0.01);
}

TEST_CASE("PeakDetector: pure noise gives no significant Lomb-Scargle peak", "[spectral][ls][peaks]")
{
    constexpr std::size_t N = 1500;
    const auto t = loki::test::timeAxis(N, 1.0);
    const auto y = loki::test::whiteNoise(N, 1.0, 7U);
    auto r = LombScargle(LombScargleParams{}).compute(t, y);
    PeakDetector(PeakDetectorParams{}).detect(r);
    REQUIRE(r.peaks.empty());
}

TEST_CASE("PeakDetector: two sinusoids ranked by amplitude", "[spectral][peaks]")
{
    constexpr std::size_t N = 4096;
    const auto y = loki::test::add(loki::test::sine(N, 1.0, 128.0, 5.0),
                                   loki::test::sine(N, 1.0, 16.0, 2.0));
    FftParams fp;
    fp.windowFunction = "rectangular";
    auto r = FftAnalyzer(fp, 1.0).compute(y);

    PeakDetectorParams pp;
    pp.topN = 2;
    PeakDetector(pp).detect(r);

    REQUIRE(r.peaks.size() == 2);
    REQUIRE(r.peaks[0].rank == 1);
    REQUIRE_THAT(r.peaks[0].periodDays, WithinRel(128.0, 1.0e-9));
    REQUIRE_THAT(r.peaks[1].periodDays, WithinRel(16.0,  1.0e-9));
    REQUIRE_THAT(r.peaks[0].power, WithinAbs(1.0, 1.0e-12));
    REQUIRE(r.peaks[1].power < 1.0);
}

TEST_CASE("PeakDetector: period limits filter peaks", "[spectral][peaks]")
{
    constexpr std::size_t N = 4096;
    const auto y = loki::test::add(loki::test::sine(N, 1.0, 128.0, 5.0),
                                   loki::test::sine(N, 1.0, 16.0, 2.0));
    FftParams fp;
    fp.windowFunction = "rectangular";
    auto r = FftAnalyzer(fp, 1.0).compute(y);

    PeakDetectorParams pp;
    pp.topN          = 5;
    pp.maxPeriodDays = 50.0;
    PeakDetector(pp).detect(r);

    REQUIRE_FALSE(r.peaks.empty());
    REQUIRE_THAT(r.peaks[0].periodDays, WithinRel(16.0, 1.0e-9));
    for (const auto& pk : r.peaks) {
        REQUIRE(pk.periodDays <= 50.0);
    }
}
