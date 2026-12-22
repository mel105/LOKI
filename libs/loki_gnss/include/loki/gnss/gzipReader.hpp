#pragma once

#include <string>

namespace loki::gnss {

/**
 * @brief Reads a whole text file, gzip-compressed or plain, into memory.
 *
 * Uses zlib, so no external gzip program is needed (a Windows PC without
 * MSYS2 or Git has none). Carriage returns are removed.
 *
 * @param filePath  File to read.
 * @return          Decompressed content.
 * @throws FileNotFoundException  if the file cannot be opened.
 * @throws ParseException         if the file is empty, truncated or corrupt.
 */
[[nodiscard]] std::string readGzipText(const std::string& filePath);

} // namespace loki::gnss
