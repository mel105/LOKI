#include <loki/gnss/gzipReader.hpp>
#include <loki/core/exceptions.hpp>

#include <zlib.h>

#include <cstddef>
#include <vector>

using namespace loki;

namespace loki::gnss {

std::string readGzipText(const std::string& filePath)
{
    constexpr std::size_t CHUNK_BYTES = 1U << 16;

    gzFile gz = ::gzopen(filePath.c_str(), "rb");
    if (!gz)
        throw FileNotFoundException("readGzipText: cannot open '" + filePath + "'.");

    std::string text;
    std::vector<char> chunk(CHUNK_BYTES);
    int n = 0;
    while ((n = ::gzread(gz, chunk.data(), static_cast<unsigned>(chunk.size()))) > 0)
        text.append(chunk.data(), static_cast<std::size_t>(n));
    // gzclose reports a truncated file, which gzread returns as a short read.
    const int closed = ::gzclose(gz);
    if (n < 0 || closed != Z_OK || text.empty())
        throw ParseException("readGzipText: '" + filePath + "' is empty or corrupt.");

    std::erase(text, '\r');  // files written on Windows
    return text;
}

} // namespace loki::gnss
