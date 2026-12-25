#pragma once

#include "loki/multivariate/multivariateConfig.hpp"
#include "loki/multivariate/multivariateResult.hpp"
#include "loki/multivariate/multivariateSeries.hpp"

#include <string>

namespace loki::multivariate {

/**
 * @brief Writes the results of loki_multivariate as CSV tables.
 *
 * Output: OUTPUT/CSV/multivariate_<stem>_<table>.csv, one table for the
 * assembled channels and one for each method that was run (ccf, pca, mssa,
 * var, factor, cca, lda, mahalanobis, manova). Columns of one table can have
 * different lengths, see loki::io::CsvTable.
 */
class MultivariateCsvExport {
public:

    explicit MultivariateCsvExport(const MultivariateAppConfig& cfg);

    /**
     * @brief Writes all tables.
     * @param data   Assembled multivariate series.
     * @param result Aggregated analysis result.
     * @param stem   Dataset stem for output file naming.
     * @throws IoException if a file cannot be written.
     */
    void write(const MultivariateSeries& data,
               const MultivariateResult& result,
               const std::string&        stem) const;

private:

    const MultivariateAppConfig& m_cfg;
};

} // namespace loki::multivariate
