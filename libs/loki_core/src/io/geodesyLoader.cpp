#include <loki/io/geodesyLoader.hpp>
#include <loki/core/exceptions.hpp>
#include <loki/core/logger.hpp>

#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace loki::io;

// ---------------------------------------------------------------------------
// Private helpers
// ---------------------------------------------------------------------------

std::vector<double> GeodesyLoader::_tokenise(const std::string& line, char delim)
{
    std::vector<double> vals;
    std::stringstream   ss(line);
    std::string         token;
    while (std::getline(ss, token, delim)) {
        if (token.empty()) continue;
        try {
            vals.push_back(std::stod(token));
        } catch (...) {
            throw loki::ParseException(
                "GeodesyLoader: cannot parse token '" + token + "'");
        }
    }
    return vals;
}

Eigen::MatrixXd GeodesyLoader::_upperTriangleToMatrix(
    const std::vector<double>& vals, int N, std::size_t offset)
{
    int expected = N * (N + 1) / 2;
    if (static_cast<int>(vals.size()) - static_cast<int>(offset) < expected)
        throw loki::ParseException(
            "GeodesyLoader: not enough columns for " + std::to_string(N)
            + "x" + std::to_string(N) + " covariance");

    Eigen::MatrixXd C = Eigen::MatrixXd::Zero(N, N);
    std::size_t idx = offset;
    for (int i = 0; i < N; ++i)
        for (int j = i; j < N; ++j) {
            C(i, j) = vals[idx];
            C(j, i) = vals[idx];
            ++idx;
        }
    return C;
}

Eigen::MatrixXd GeodesyLoader::_sigmaCorrelationToMatrix(
    const std::vector<double>& vals, int N, std::size_t offset, int lineNo)
{
    const auto n = static_cast<std::size_t>(N);
    Eigen::MatrixXd C = Eigen::MatrixXd::Zero(N, N);
    std::size_t idx = offset + n;
    for (std::size_t i = 0; i < n; ++i) {
        const double si = vals[offset + i];
        if (!(si >= 0.0))
            throw loki::ParseException(
                "GeodesyLoader: line " + std::to_string(lineNo)
                + ": standard deviation must not be negative");
        const auto r = static_cast<Eigen::Index>(i);
        C(r, r) = si * si;
        for (std::size_t j = i + 1; j < n; ++j) {
            const double rho = vals[idx++];
            if (!(rho >= -1.0 && rho <= 1.0))
                throw loki::ParseException(
                    "GeodesyLoader: line " + std::to_string(lineNo)
                    + ": correlation " + std::to_string(rho)
                    + " is not between -1 and 1. Does the file hold a covariance matrix?");
            const auto c = static_cast<Eigen::Index>(j);
            C(r, c) = rho * si * vals[offset + j];
            C(c, r) = C(r, c);
        }
    }
    return C;
}

// ---------------------------------------------------------------------------
// _resolvePath
// ---------------------------------------------------------------------------

std::filesystem::path GeodesyLoader::_resolvePath() const
{
    std::filesystem::path p(m_input.file);
    if (p.is_absolute()) return p;
    return m_cfg.workspace / "INPUT" / p;
}

// ---------------------------------------------------------------------------
// Constructor
// ---------------------------------------------------------------------------

GeodesyLoader::GeodesyLoader(const AppConfig& cfg, const GeodesyInputConfig& input)
    : m_cfg(cfg)
    , m_input(input)
{
    int ss = m_input.stateSize;
    if (ss != 2 && ss != 3 && ss != 6)
        throw loki::ConfigException(
            "GeodesyLoader: stateSize must be 2, 3 or 6, got "
            + std::to_string(ss));
    if (m_input.measurementColumns < 0)
        throw loki::ConfigException("GeodesyLoader: measurementColumns must not be negative");
    if (m_input.accuracyFormat != "covariance"
        && m_input.accuracyFormat != "sigma_correlation")
        throw loki::ConfigException(
            "GeodesyLoader: accuracy_format '" + m_input.accuracyFormat
            + "' not recognised. Valid: covariance, sigma_correlation.");
}

// ---------------------------------------------------------------------------
// load()
// ---------------------------------------------------------------------------

GeodesyLoadResult GeodesyLoader::load() const
{
    std::filesystem::path resolvedPath = _resolvePath();
    std::ifstream         file(resolvedPath);
    if (!file.is_open())
        throw loki::FileNotFoundException(
            "GeodesyLoader: cannot open '" + resolvedPath.string() + "'");

    int  N        = m_input.stateSize;
    const std::string& delimStr = m_input.delimiter;
    char delim    = delimStr.empty() ? ';' : delimStr[0];
    int  covElems = N * (N + 1) / 2;   // 6 for N=3, 21 for N=6
    int  M        = m_input.measurementColumns;
    int  covStart = N + 2 * M;         // after the measured values and their sigmas
    int  fullCols = covStart + covElems;

    GeodesyLoadResult res;
    res.filePath    = resolvedPath;
    res.coordSystem = m_input.coordSystem;
    res.stateSize   = N;

    bool hasCov   = false;
    bool hasSigma = false;
    bool covKnown = false;

    std::string line;
    int         lineNo = 0;

    while (std::getline(file, line)) {
        ++lineNo;

        // Strip Windows \r
        if (!line.empty() && line.back() == '\r') line.pop_back();

        // Skip comments and blank lines
        if (line.empty() || line[0] == '#') { ++res.linesSkipped; continue; }

        if (m_input.pointNames) {
            const std::size_t end  = line.find(delim);
            std::string       name = line.substr(0, end);
            const std::size_t from = name.find_first_not_of(" \t\"");
            const std::size_t to   = name.find_last_not_of(" \t\"");
            if (end == std::string::npos || from == std::string::npos)
                throw loki::ParseException(
                    "GeodesyLoader: line " + std::to_string(lineNo)
                    + " must start with the name of the point and its coordinates");
            res.names.push_back(name.substr(from, to - from + 1));
            line.erase(0, end + 1);
        }

        std::vector<double> vals = _tokenise(line, delim);
        if (vals.empty()) { ++res.linesSkipped; continue; }

        // A height without accuracy may follow the plane coordinates, nothing else.
        if (N == 2 && vals.size() != 2 && vals.size() != 3
            && static_cast<int>(vals.size()) != fullCols)
            throw loki::ParseException(
                "GeodesyLoader: line " + std::to_string(lineNo) + " has "
                + std::to_string(vals.size()) + " columns, a point in a plane needs 2 coordinates, "
                  "then nothing, the height or 3 columns of accuracy");

        // Detect covariance columns from first data line
        if (!covKnown) {
            if (static_cast<int>(vals.size()) >= fullCols) {
                hasCov = true;
                LOKI_INFO("GeodesyLoader: covariance columns detected (N="
                          + std::to_string(N) + ")");
            } else if (static_cast<int>(vals.size()) >= N + M) {
                hasCov = false;
            } else {
                throw loki::ParseException(
                    "GeodesyLoader: line " + std::to_string(lineNo)
                    + " has too few columns (" + std::to_string(vals.size())
                    + ", expected >= " + std::to_string(N + M) + ")");
            }
            hasSigma = M > 0 && static_cast<int>(vals.size()) >= covStart;
            covKnown = true;
        }

        // Enforce consistent column count
        const int needed = hasCov ? fullCols : hasSigma ? covStart : N + M;
        if (static_cast<int>(vals.size()) < needed)
            throw loki::ParseException(
                "GeodesyLoader: line " + std::to_string(lineNo)
                + " expected " + std::to_string(needed) + " columns, got "
                + std::to_string(vals.size()));

        // Parse state vector
        Eigen::VectorXd pos(N);
        for (int i = 0; i < N; ++i)
            pos(i) = vals[static_cast<std::size_t>(i)];
        res.positions.push_back(pos);

        const auto column = [&](int first) {
            return Eigen::VectorXd(
                Eigen::Map<const Eigen::VectorXd>(vals.data() + first, M));
        };
        if (M > 0) res.measurements.push_back(column(N));
        if (hasSigma) {
            res.measurementSigmas.push_back(column(N + M));
            if (!(res.measurementSigmas.back().minCoeff() >= 0.0))
                throw loki::ParseException(
                    "GeodesyLoader: line " + std::to_string(lineNo)
                    + ": standard deviation must not be negative");
        }

        // Parse covariance (upper triangle)
        if (hasCov)
            res.covariances.push_back(
                m_input.accuracyFormat == "sigma_correlation"
                ? _sigmaCorrelationToMatrix(vals, N, static_cast<std::size_t>(covStart), lineNo)
                : _upperTriangleToMatrix(vals, N, static_cast<std::size_t>(covStart)));

        ++res.linesRead;
    }

    if (res.positions.empty())
        throw loki::DataException(
            "GeodesyLoader: no data rows found in '"
            + resolvedPath.string() + "'");

    LOKI_INFO("GeodesyLoader: loaded " + std::to_string(res.positions.size())
              + " points from '" + resolvedPath.string() + "'");
    return res;
}
