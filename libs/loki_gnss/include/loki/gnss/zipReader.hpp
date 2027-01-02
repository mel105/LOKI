#pragma once

#include <string>
#include <utility>
#include <vector>

namespace loki::gnss {

/**
 * @brief Files in a ZIP archive that is in memory.
 *
 * Knows files stored without compression and with deflate, which is what web
 * services send. ZIP64, encryption and archives in several parts are refused.
 *
 * @param bytes  Content of the archive.
 * @return Names and contents of the files, folders are left out.
 * @throws ParseException when it is not a ZIP archive or it is damaged.
 */
std::vector<std::pair<std::string, std::string>> readZip(const std::string& bytes);

} // namespace loki::gnss
