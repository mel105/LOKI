#include <loki/gnss/zipReader.hpp>

#include <loki/core/exceptions.hpp>

#include <zlib.h>

#include <cstdint>

using namespace loki;

namespace loki::gnss {

namespace {

/// Little-endian number of 2 or 4 bytes.
std::uint32_t number(const std::string& bytes, std::size_t at, std::size_t size)
{
    if (at > bytes.size() || size > bytes.size() - at) throw ParseException("The ZIP archive is damaged (too short).");
    std::uint32_t v = 0;
    for (std::size_t i = size; i-- > 0;) v = (v << 8U) | static_cast<unsigned char>(bytes[at + i]);
    return v;
}

std::string inflateRaw(const std::string& bytes, std::size_t at, std::size_t packed, std::size_t size)
{
    std::string out(size + 1, '\0');                   // one more byte shows that there is more data
    std::string in = bytes.substr(at, packed);
    z_stream    z{};
    if (inflateInit2(&z, -MAX_WBITS) != Z_OK) throw ParseException("zlib cannot start.");
    z.next_in   = reinterpret_cast<Bytef*>(in.data());
    z.avail_in  = static_cast<uInt>(in.size());
    z.next_out  = reinterpret_cast<Bytef*>(out.data());
    z.avail_out = static_cast<uInt>(out.size());
    const int  state = inflate(&z, Z_FINISH);
    const auto total = z.total_out;
    inflateEnd(&z);
    if (state != Z_STREAM_END || total != size) throw ParseException("The ZIP archive is damaged (deflate).");
    out.resize(size);
    return out;
}

} // namespace

std::vector<std::pair<std::string, std::string>> readZip(const std::string& bytes)
{
    // Layout by the specification APPNOTE of PKWARE: a list of files is at the end.
    constexpr std::size_t   END_SIZE = 22, ENTRY_SIZE = 46, LOCAL_SIZE = 30;
    constexpr std::uint32_t ENTRY_MARK = 0x02014b50, LOCAL_MARK = 0x04034b50, STORED = 0, DEFLATED = 8;
    constexpr std::uint32_t ENCRYPTED = 1, IS_ZIP64 = 0xffffffff;
    constexpr std::size_t   LARGEST = 256U * 1024U * 1024U;
    const std::size_t       end = bytes.rfind("PK\x05\x06");
    if (end == std::string::npos || bytes.size() - end < END_SIZE) throw ParseException("This is not a ZIP archive.");
    const std::uint32_t count = number(bytes, end + 10, 2);
    std::size_t         at    = number(bytes, end + 16, 4);
    std::vector<std::pair<std::string, std::string>> out;
    for (std::uint32_t i = 0; i < count; ++i) {
        if (number(bytes, at, 4) != ENTRY_MARK) throw ParseException("The ZIP archive is damaged (list of files).");
        const std::uint32_t flags = number(bytes, at + 8, 2), method = number(bytes, at + 10, 2);
        const std::uint32_t check = number(bytes, at + 16, 4), packed = number(bytes, at + 20, 4),
                            size = number(bytes, at + 24, 4);
        const std::size_t   nameSize = number(bytes, at + 28, 2);
        const std::size_t   next = at + ENTRY_SIZE + nameSize + number(bytes, at + 30, 2) + number(bytes, at + 32, 2);
        const std::size_t   local = number(bytes, at + 42, 4);
        if (next > bytes.size()) throw ParseException("The ZIP archive is damaged (too short).");
        const std::string name = bytes.substr(at + ENTRY_SIZE, nameSize);
        at = next;
        if (!name.empty() && name.back() == '/') continue;
        if ((flags & ENCRYPTED) != 0 || packed == IS_ZIP64 || size == IS_ZIP64 || local == IS_ZIP64 || size > LARGEST
            || (method != STORED && method != DEFLATED))
            throw ParseException("This kind of ZIP archive is not supported: " + name);
        if (number(bytes, local, 4) != LOCAL_MARK) throw ParseException("The ZIP archive is damaged: " + name);
        const std::size_t data = local + LOCAL_SIZE + number(bytes, local + 26, 2) + number(bytes, local + 28, 2);
        if (data > bytes.size() || packed > bytes.size() - data || (method == STORED && packed != size))
            throw ParseException("The ZIP archive is damaged: " + name);
        std::string text = method == STORED ? bytes.substr(data, size) : inflateRaw(bytes, data, packed, size);
        if (crc32(0L, reinterpret_cast<const Bytef*>(text.data()), static_cast<uInt>(text.size())) != check)
            throw ParseException("The ZIP archive is damaged (check sum): " + name);
        out.emplace_back(name, std::move(text));
    }
    return out;
}

} // namespace loki::gnss
