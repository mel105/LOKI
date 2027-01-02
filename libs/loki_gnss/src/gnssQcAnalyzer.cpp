#include <loki/gnss/gnssQcAnalyzer.hpp>

#include "qcFormat.hpp"
#include "qcRating.hpp"

#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>
#include <loki/gnss/signalBands.hpp>

#include <algorithm>
#include <cmath>

using namespace loki;

namespace loki::gnss {

using qcreport::fixed;
using qcrating::atLeast;
using qcrating::atMost;
using qcrating::join;
using qcrating::limitText;

namespace {

/// Semi-codeless tracking of the encrypted GPS code is weak on good receivers too.
bool isSemiCodeless(const SignalQuality& s)
{
    return s.system == GnssSystem::GPS && s.name.size() == 2
        && (s.name[1] == 'W' || s.name[1] == 'N' || s.name[1] == 'D');
}

} // namespace

std::string verdictName(QcVerdict verdict)
{
    switch (verdict) {
        case QcVerdict::GOOD:    return "GOOD";
        case QcVerdict::WARNING: return "WARNING";
        default:                 return "BAD";
    }
}

QcVerdict worstVerdict(const std::vector<QcCheck>& checks)
{
    QcVerdict worst = QcVerdict::GOOD;
    for (const auto& c : checks) worst = std::max(worst, c.verdict);
    return worst;
}

std::vector<QcCheck> rateObservations(const ObsFile& obs, const ObsQualityResult& r,
                                      const GnssQcLimits& limits)
{
    std::vector<QcCheck> out;

    // -- Header ------------------------------------------------------------------
    {
        constexpr double         SAME_INTERVAL_S = 1.0e-3;
        std::vector<std::string> problems;
        if (obs.receiver.antennaType.empty()) problems.push_back("no antenna type, its phase centre cannot be corrected");
        if (obs.receiver.receiverType.empty()) problems.push_back("no receiver type");
        if (obs.interval > 0.0 && std::abs(obs.interval - r.intervalS) > SAME_INTERVAL_S)
            problems.push_back("interval " + fixed(obs.interval, 3) + " s, but the data have "
                               + fixed(r.intervalS, 3) + " s");
        QcVerdict verdict = problems.empty() ? QcVerdict::GOOD : QcVerdict::WARNING;
        if (std::isfinite(r.headerDistanceM)) {
            const QcVerdict v = atMost(r.headerDistanceM, limits.headerPositionM);
            if (v != QcVerdict::GOOD)
                problems.push_back("position is " + fixed(r.headerDistanceM, 0) + " m from the computed one"
                                   + limitText(v, limits.headerPositionM, 0, " m"));
            verdict = std::max(verdict, v);
        }
        out.push_back({"Header", verdict, problems.empty() ? "complete, agrees with the data" : join(problems)});
    }

    // -- Epochs ------------------------------------------------------------------
    {
        const double percent = 100.0 * static_cast<double>(r.nEpochs) / static_cast<double>(r.nExpectedEpochs);
        const QcVerdict v    = atLeast(percent, limits.epochsPercent);
        out.push_back({"Epochs", v, fixed(percent, 2) + " % recorded, " + std::to_string(r.gaps.size()) + " gaps"
                                        + limitText(v, limits.epochsPercent, 1, " %")});
    }
    if (r.nDisorderedEpochs > 0)
        out.push_back({"Order of epochs", QcVerdict::WARNING,
                       std::to_string(r.nDisorderedEpochs) + " epochs are repeated or older than the previous one"});

    // -- Constellations ------------------------------------------------------------
    for (const auto& s : r.systems) {
        const std::string name = systemConfigName(s.system);
        if (r.hasElevations && s.nExpected > 0) {
            const double percent = 100.0 * static_cast<double>(s.nComplete) / static_cast<double>(s.nExpected);
            QcVerdict    v       = atLeast(percent, limits.observationsPercent);
            std::string  text    = fixed(percent, 1) + " % complete" + limitText(v, limits.observationsPercent, 1, " %");
            if (s.singleFrequency.size() == s.nSatellites) {
                v = std::max(v, QcVerdict::WARNING);
                text += "; only one frequency";
            } else if (!s.singleFrequency.empty()) {
                text += "; only one frequency: " + join(s.singleFrequency);
            }
            out.push_back({"Observations " + name, v, text});
        }
        if (s.nObserved > 0) {
            const auto rateOf = [&s](std::size_t n) {
                return 1000.0 * static_cast<double>(n) / static_cast<double>(s.nObserved);
            };
            const double rate = rateOf(s.nInterruptions);
            QcVerdict    v    = atMost(rate, limits.slipsPer1000);
            std::string  text = fixed(rate, 2) + " interruptions in 1000 observations"
                              + limitText(v, limits.slipsPer1000, 1, "");
            if (v != QcVerdict::GOOD) {
                text += "; most of them " + s.worstSatellite + ": " + std::to_string(s.nWorstInterruptions)
                      + " of " + std::to_string(s.nInterruptions);
                // One satellite can be left out, the rest of the file is usable.
                if (atMost(rateOf(s.nInterruptions - s.nWorstInterruptions), limits.slipsPer1000) == QcVerdict::GOOD)
                    v = QcVerdict::WARNING;
            }
            out.push_back({"Phase " + name, v, text});
        }
        if (!s.neverTracked.empty())
            out.push_back({"Satellites " + name, QcVerdict::WARNING, "never recorded: " + join(s.neverTracked)});
    }

    // -- Signals: one line for each criterion, naming the signals over the limit ------
    const auto rateSignals = [&](const std::string& title, const GnssQcLimit& limit, const std::string& unit,
                                 int decimals, const auto& value, const auto& verdictOf) {
        QcVerdict                worst = QcVerdict::GOOD;
        std::vector<std::string> named;
        double                   low = std::numeric_limits<double>::infinity(), high = -low;
        for (const auto& s : r.signals) {
            const double x = value(s);
            if (!std::isfinite(x)) continue;
            low  = std::min(low, x);
            high = std::max(high, x);
            const QcVerdict v = verdictOf(x, limit);
            if (v != QcVerdict::GOOD) named.push_back(systemLetter(s.system) + s.name + " " + fixed(x, decimals));
            worst = std::max(worst, v);
        }
        if (high < low) return;
        out.push_back({title, worst, fixed(low, decimals) + " to " + fixed(high, decimals) + unit
                                         + (named.empty() ? "" : "; over the limit: " + join(named))});
    };
    rateSignals("Multipath", limits.multipathM, " m", 2,
                [](const SignalQuality& s) { return s.overMask.multipath(); }, atMost);
    rateSignals("Signal strength", limits.signalDbHz, " dB-Hz", 1,
                [&r](const SignalQuality& s) {
                    if (isSemiCodeless(s)) return std::numeric_limits<double>::quiet_NaN();
                    return r.hasElevations ? s.high.strength() : s.overMask.strength();
                }, atLeast);

    // -- Clock ----------------------------------------------------------------------
    {
        const auto codeOnly = std::count_if(r.clockJumps.begin(), r.clockJumps.end(),
                                            [](const ClockJump& j) { return j.codeOnly; });
        // Jumps of both code and phase are the normal steering of some receivers.
        const std::string text = r.clockJumps.empty() ? "no jumps"
            : std::to_string(r.clockJumps.size()) + " jumps, " + std::to_string(codeOnly) + " of them only in the codes";
        out.push_back({"Receiver clock", codeOnly > 0 ? QcVerdict::WARNING : QcVerdict::GOOD, text});
    }
    return out;
}

GnssQcAnalyzer::GnssQcAnalyzer(const GnssQcAppConfig& cfg) : m_cfg(cfg) {}

std::filesystem::path GnssQcAnalyzer::_table(const std::string& name) const
{
    return m_cfg.csvDir / ("gnss_qc_" + m_cfg.gnss.station + "_" + name + ".csv");
}

QcFindings GnssQcAnalyzer::run(const QcInputs& in) const
{
    if (in.obs == nullptr && in.sp3 == nullptr && in.clk == nullptr)
        throw DataException("Nothing to check: there is no OBS, SP3 or CLK file.");
    const GnssQcLimits& limits  = m_cfg.gnssQc.limits;
    const auto&         systems = m_cfg.gnss.constellations;
    QcFindings          f;
    // Products must cover the observations.
    const auto covers = [&in](const GpsTime& first, const GpsTime& last) -> QcCheck {
        const double from = in.obs->epochs.front().time.totalSeconds(), to = in.obs->epochs.back().time.totalSeconds();
        const double missing = std::max(0.0, first.totalSeconds() - from) + std::max(0.0, to - last.totalSeconds());
        constexpr double SHORT_S = 300.0;      // the clock of the midnight is in the next file
        if (missing <= SHORT_S) return {"Time of observations", QcVerdict::GOOD, "covered"};
        return {"Time of observations", QcVerdict::BAD,
                "not covered: " + fixed(std::min(missing, to - from) / 60.0, 0) + " of " + fixed((to - from) / 60.0, 0) + " min"};
    };

    if (in.obs != nullptr) {
        const ObsQuality quality(m_cfg.gnssQc, systems, m_cfg.gnss.elevationMaskDeg);
        f.observations = quality.analyze(*in.obs, in.nav);
        f.files.push_back({"OBS", rateObservations(*in.obs, *f.observations, limits)});
    }
    SatelliteClocks clocks;
    if (in.sp3 != nullptr) {
        LOKI_INFO("Computing an orbit of every satellite...");
        f.orbits    = OrbitQuality(limits.positionErrorM.warning, systems).analyze(*in.sp3);
        auto checks = rateOrbits(*f.orbits, limits);
        if (in.obs != nullptr) checks.push_back(covers(f.orbits->epochs.front(), f.orbits->epochs.back()));
        clocks = clocksOf(*in.sp3);
        if (in.clk == nullptr && !clocks.empty()) {
            f.clocks = ClockQuality(limits.clockJumpNs.warning, systems).analyze(clocks);
            for (QcCheck& c : rateClocks(*f.clocks, nullptr, limits)) {
                c.name = "Clocks: " + c.name;
                checks.push_back(std::move(c));
            }
        }
        f.files.push_back({"SP3", std::move(checks)});
    }
    if (in.clk != nullptr) {
        const SatelliteClocks own = clocksOf(*in.clk);
        f.clocks                  = ClockQuality(limits.clockJumpNs.warning, systems).analyze(own);
        const ClockAgreement agreement = compareClocks(own, clocks);
        auto checks = rateClocks(*f.clocks, agreement.nCompared > 0 ? &agreement : nullptr, limits);
        if (in.obs != nullptr) checks.push_back(covers(f.clocks->first, f.clocks->last));
        f.files.push_back({"CLK", std::move(checks)});
        clocks = own;
    }
    if (in.nav != nullptr && in.sp3 != nullptr) {
        f.broadcast = compareBroadcast(*in.nav, *in.sp3, clocks, in.antex, systems);
        f.files.push_back({"NAV", rateBroadcast(*f.broadcast, limits)});
    }

    for (const QcFile& file : f.files) {
        for (const auto& c : file.checks) {
            const std::string text = file.kind + " " + c.name + ": " + verdictName(c.verdict) + ", " + c.reason;
            if (c.verdict == QcVerdict::GOOD) LOKI_INFO(text);
            else                              LOKI_WARNING(text);
        }
    }
    _writeProtocol(in, f);
    if (f.observations) _writeObservationTables(*f.observations);
    if (f.orbits) _writeOrbitTables(*f.orbits);
    if (f.clocks) _writeClockTable(*f.clocks);
    if (f.broadcast) _writeBroadcastTable(*f.broadcast);
    for (const QcFile& file : f.files) LOKI_INFO(file.kind + " file: " + verdictName(worstVerdict(file.checks)));
    return f;
}

} // namespace loki::gnss
