#include "loki/multivariate/multivariateCsvExport.hpp"

#include "loki/io/csvTable.hpp"

#include <algorithm>
#include <filesystem>
#include <set>
#include <vector>

using namespace loki;

namespace loki::multivariate {

namespace {

using loki::io::CsvTable;

std::vector<double> toVector(const Eigen::VectorXd& v)
{
    return std::vector<double>(v.data(), v.data() + v.size());
}

std::vector<double> toDoubles(const std::vector<int>& v)
{
    return std::vector<double>(v.begin(), v.end());
}

/// 1, 2, ..., n
std::vector<double> numbers(Eigen::Index n)
{
    std::vector<double> out;
    for (Eigen::Index i = 1; i <= n; ++i) out.push_back(static_cast<double>(i));
    return out;
}

/// Adds the columns of a matrix as prefix1, prefix2, ...
void addMatrix(CsvTable& table, const std::string& prefix, const Eigen::MatrixXd& m)
{
    for (Eigen::Index c = 0; c < m.cols(); ++c) {
        table.add(prefix + std::to_string(c + 1), toVector(m.col(c)));
    }
}

/// Time axis of results that start later than the series (VAR loses its order).
std::vector<double> lastEpochs(const std::vector<double>& mjd, Eigen::Index n)
{
    const auto count = std::min(mjd.size(), static_cast<std::size_t>(n));
    return std::vector<double>(mjd.end() - static_cast<std::ptrdiff_t>(count), mjd.end());
}

CsvTable channelsTable(const MultivariateSeries& data, const std::vector<double>& mjd)
{
    CsvTable table;
    table.add("mjd", mjd);
    for (Eigen::Index j = 0; j < data.nChannels(); ++j) {
        table.add(data.channelName(j), toVector(data.channel(j)));
    }
    return table;
}

CsvTable ccfTable(const std::vector<CcfPairResult>& ccf)
{
    CsvTable table;
    std::vector<double> lag;
    for (int k = -ccf.front().maxLag; k <= ccf.front().maxLag; ++k) {
        lag.push_back(static_cast<double>(k));
    }
    table.add("lag", lag);
    std::vector<std::string> nameA, nameB;
    for (std::size_t i = 0; i < ccf.size(); ++i) {
        table.add("ccf_" + std::to_string(i + 1), ccf[i].ccf);
        nameA.push_back(ccf[i].nameA);
        nameB.push_back(ccf[i].nameB);
    }
    table.addText("channel_a", nameA);
    table.addText("channel_b", nameB);
    table.add("threshold", ccf.front().threshold);
    return table;
}

CsvTable pcaTable(const PcaResult& r, const std::vector<double>& mjd,
                  const std::vector<std::string>& names)
{
    CsvTable table;
    table.add("mjd", mjd);
    addMatrix(table, "score_", r.scores);
    table.add("component", numbers(r.explainedVarRatio.size()));
    table.add("explained", toVector(r.explainedVarRatio));
    table.addText("channel", names);
    addMatrix(table, "loading_", r.loadings);
    return table;
}

CsvTable mssaTable(const MssaResult& r, const std::vector<double>& mjd)
{
    CsvTable table;
    table.add("mjd", mjd);
    addMatrix(table, "rc_", r.reconstruction);
    table.add("component", numbers(r.explainedVarRatio.size()));
    table.add("explained", toVector(r.explainedVarRatio));
    table.add("window", static_cast<double>(r.window));
    return table;
}

CsvTable varTable(const VarResult& r, const std::vector<double>& mjd,
                  const std::vector<std::string>& names)
{
    CsvTable table;
    table.add("mjd", lastEpochs(mjd, r.residuals.rows()));
    addMatrix(table, "residual_", r.residuals);
    table.addText("channel", names);
    table.add("order", static_cast<double>(r.order));

    std::vector<double> lag, to, from, value;
    for (std::size_t k = 0; k < r.coefficients.size(); ++k) {
        for (Eigen::Index i = 0; i < r.coefficients[k].rows(); ++i) {
            for (Eigen::Index j = 0; j < r.coefficients[k].cols(); ++j) {
                lag.push_back(static_cast<double>(k + 1));
                to.push_back(static_cast<double>(i + 1));
                from.push_back(static_cast<double>(j + 1));
                value.push_back(r.coefficients[k](i, j));
            }
        }
    }
    table.add("coef_lag", lag);
    table.add("coef_to", to);
    table.add("coef_from", from);
    table.add("coef", value);

    std::vector<double> gFrom, gTo, gF, gP, gSignificant;
    for (const GrangerResult& g : r.granger) {
        gFrom.push_back(static_cast<double>(g.fromChannel + 1));
        gTo.push_back(static_cast<double>(g.toChannel + 1));
        gF.push_back(g.fStat);
        gP.push_back(g.pValue);
        gSignificant.push_back(g.significant ? 1.0 : 0.0);
    }
    table.add("granger_from", gFrom);
    table.add("granger_to", gTo);
    table.add("granger_f", gF);
    table.add("granger_p", gP);
    table.add("granger_significant", gSignificant);
    return table;
}

CsvTable factorTable(const FactorAnalysisResult& r, const std::vector<double>& mjd,
                     const std::vector<std::string>& names)
{
    CsvTable table;
    table.add("mjd", mjd);
    addMatrix(table, "score_", r.scores);
    table.addText("channel", names);
    addMatrix(table, "loading_", r.loadings);
    table.add("communality", toVector(r.communalities));
    table.addText("rotation", {r.rotationMethod});
    return table;
}

CsvTable ccaTable(const CcaResult& r, const std::vector<double>& mjd)
{
    CsvTable table;
    table.add("mjd", mjd);
    addMatrix(table, "x_", r.scoresX);
    addMatrix(table, "y_", r.scoresY);
    table.add("pair", numbers(r.canonicalCorrelations.size()));
    table.add("correlation", toVector(r.canonicalCorrelations));
    return table;
}

CsvTable ldaTable(const LdaResult& r)
{
    // Predicted classes are positions in the sorted list of labels.
    const std::set<int>    unique(r.trueLabels.begin(), r.trueLabels.end());
    const std::vector<int> labels(unique.begin(), unique.end());
    std::vector<double> predicted;
    for (const int k : r.predictedLabels) {
        predicted.push_back(static_cast<double>(labels.at(static_cast<std::size_t>(k))));
    }

    CsvTable table;
    addMatrix(table, "ld_", r.scores);
    table.add("true_label", toDoubles(r.trueLabels));
    table.add("predicted_label", predicted);
    table.add("accuracy", r.accuracy);
    table.addText("method", {r.isQda ? "QDA" : "LDA"});
    return table;
}

CsvTable mahalanobisTable(const MahalanobisResult& r, const std::vector<double>& mjd)
{
    std::vector<double> flag;
    for (const bool b : r.isOutlier) flag.push_back(b ? 1.0 : 0.0);
    CsvTable table;
    table.add("mjd", mjd);
    table.add("distance2", toVector(r.distances));
    table.add("outlier", flag);
    table.add("threshold", r.chi2Critical);
    table.add("n_channels", static_cast<double>(r.nChannels));
    return table;
}

CsvTable manovaTable(const ManovaResult& r, const std::vector<std::string>& names)
{
    CsvTable table;
    table.add("root", numbers(r.eigenvalues.size()));
    table.add("eigenvalue", toVector(r.eigenvalues));
    table.addText("channel", names);
    for (std::size_t g = 0; g < r.groupMeans.size(); ++g) {
        table.add("mean_" + std::to_string(g + 1), toVector(r.groupMeans[g]));
    }
    table.add("wilks_lambda", r.wilksLambda);
    table.add("wilks_p", r.wilksPvalue);
    return table;
}

} // namespace

MultivariateCsvExport::MultivariateCsvExport(const MultivariateAppConfig& cfg)
    : m_cfg(cfg)
{}

void MultivariateCsvExport::write(const MultivariateSeries& data,
                                  const MultivariateResult& result,
                                  const std::string&        stem) const
{
    const std::vector<double>       mjd   = data.mjdAxis();
    const std::vector<std::string>& names = data.channelNames();
    const auto path = [&](const std::string& table) {
        return m_cfg.csvDir / ("multivariate_" + stem + "_" + table + ".csv");
    };

    channelsTable(data, mjd).write(path("channels"));
    if (!result.ccf.empty())  ccfTable(result.ccf).write(path("ccf"));
    if (result.pca)           pcaTable(*result.pca, mjd, names).write(path("pca"));
    if (result.mssa)          mssaTable(*result.mssa, mjd).write(path("mssa"));
    if (result.var_)          varTable(*result.var_, mjd, names).write(path("var"));
    if (result.factor)        factorTable(*result.factor, mjd, names).write(path("factor"));
    if (result.cca)           ccaTable(*result.cca, mjd).write(path("cca"));
    if (result.lda)           ldaTable(*result.lda).write(path("lda"));
    if (result.mahalanobis)   mahalanobisTable(*result.mahalanobis, mjd).write(path("mahalanobis"));
    if (result.manova)        manovaTable(*result.manova, names).write(path("manova"));
}

} // namespace loki::multivariate
