#include <loki/gnss/gnssQcAnalyzer.hpp>

#include "qcFormat.hpp"

#include <loki/core/logger.hpp>
#include <loki/gnss/signalBands.hpp>

#include <algorithm>
#include <cmath>

using namespace loki;

namespace loki::gnss {

using qcreport::fixed;

namespace {

/// Semi-codeless tracking of the encrypted GPS code is weak on good receivers too.
bool isSemiCodeless(const SignalQuality& s)
{
    return s.system == GnssSystem::GPS && s.name.size() == 2
        && (s.name[1] == 'W' || s.name[1] == 'N' || s.name[1] == 'D');
}

QcVerdict atLeast(double value, const GnssQcLimit& limit)
{
    return value < limit.bad ? QcVerdict::BAD : value < limit.warning ? QcVerdict::WARNING : QcVerdict::GOOD;
}

QcVerdict atMost(double value, const GnssQcLimit& limit)
{
    return value > limit.bad ? QcVerdict::BAD : value > limit.warning ? QcVerdict::WARNING : QcVerdict::GOOD;
}

/// ", limit 95 %" when the verdict is not good.
std::string limitText(QcVerdict verdict, const GnssQcLimit& limit, int decimals, const std::string& unit)
{
    if (verdict == QcVerdict::GOOD) return {};
    return ", limit " + fixed(verdict == QcVerdict::BAD ? limit.bad : limit.warning, decimals) + unit;
}

std::string join(const std::vector<std::string>& parts)
{
    std::string out;
    for (const auto& p : parts) out += (out.empty() ? "" : ", ") + p;
    return out;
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

QcVerdict GnssQcAnalyzer::run(const ObsFile& obs, const NavFile* nav) const
{
    const ObsQuality       quality(m_cfg.gnssQc, m_cfg.gnss.constellations, m_cfg.gnss.elevationMaskDeg);
    const ObsQualityResult result = quality.analyze(obs, nav);
    const auto             checks = rateObservations(obs, result, m_cfg.gnssQc.limits);
    for (const auto& c : checks) {
        const std::string text = c.name + ": " + verdictName(c.verdict) + ", " + c.reason;
        if (c.verdict == QcVerdict::GOOD) LOKI_INFO(text);
        else                              LOKI_WARNING(text);
    }
    _writeProtocol(obs, result, checks);
    _writeTables(result);
    const QcVerdict worst = worstVerdict(checks);
    LOKI_INFO("OBS file: " + verdictName(worst));
    return worst;
}

} // namespace loki::gnss
