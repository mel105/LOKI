#include <loki/gnss/gribReader.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/timeseries/timeStamp.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <limits>

using namespace loki;

namespace loki::gnss {

namespace {

/// Part of the file with a check of its end. Numbers are big-endian (WMO Manual on Codes, FM 92 GRIB edition 1).
class Section {
public:
    Section(const std::vector<unsigned char>& bytes, std::size_t at, std::size_t size, const std::string& file)
        : m_data(bytes.data() + at), m_size(size), m_file(file)
    {
        if (at > bytes.size() || size > bytes.size() - at) fail("it is too short");
    }

    /// Octets are counted from 1 as in the definition of the format.
    [[nodiscard]] std::uint32_t number(std::size_t octet, std::size_t count) const
    {
        if (octet + count - 1 > m_size) fail("a section is too short");
        std::uint32_t v = 0;
        for (std::size_t i = 0; i < count; ++i) v = (v << 8U) | m_data[octet - 1 + i];
        return v;
    }

    /// Number with the sign in its first bit.
    [[nodiscard]] double withSign(std::size_t octet, std::size_t count) const
    {
        const std::uint32_t sign = 1U << (8U * count - 1U), v = number(octet, count);
        return (v & sign) != 0 ? -static_cast<double>(v ^ sign) : static_cast<double>(v);
    }

    [[nodiscard]] bool bit(std::size_t octet, std::size_t index) const
    {
        return (number(octet + index / 8, 1) >> (7U - index % 8)) & 1U;
    }

    [[noreturn]] void fail(const std::string& why) const
    {
        throw ParseException("Cannot read the GRIB file " + m_file + ": " + why + ".");
    }

private:
    const unsigned char* m_data;
    std::size_t          m_size;
    const std::string&   m_file;
};

/// Floating point number of IBM, 32 bits.
double ibmNumber(const Section& s, std::size_t octet)
{
    const std::uint32_t head = s.number(octet, 1), fraction = s.number(octet + 1, 3);
    const double        v    = fraction * std::ldexp(1.0, -24 + 4 * (static_cast<int>(head & 0x7fU) - 64));
    return (head & 0x80U) != 0 ? -v : v;
}

GpsTime timeOf(const Section& p)
{
    // Year of the century 1 to 100 and the century; 2000 is the year 100 of the century 20.
    const int year = static_cast<int>(p.number(13, 1) + 100 * (p.number(25, 1) - 1));
    if (p.number(19, 1) != 0 && p.number(21, 1) != 10) p.fail("it is a forecast, an analysis is needed");
    std::array<char, 32> text{};
    std::snprintf(text.data(), text.size(), "%04d-%02u-%02u %02u:%02u:00", year, p.number(14, 1), p.number(15, 1),
                  p.number(16, 1), p.number(17, 1));
    try {
        return GpsTime::fromTimeStamp(::TimeStamp(std::string(text.data())));
    } catch (const std::exception&) {
        p.fail(std::string("wrong time ") + text.data());
    }
}

GribField message(const std::vector<unsigned char>& bytes, std::size_t start, std::size_t length, const std::string& file)
{
    const auto section = [&](std::size_t at) {
        const std::uint32_t size = Section(bytes, at, 3, file).number(1, 3);
        if (at + size > start + length) Section(bytes, at, 3, file).fail("a section is longer than the message");
        return std::pair{Section(bytes, at, size, file), at + size};
    };
    constexpr std::size_t   HEADER = 8;
    constexpr std::uint32_t WITH_GRID = 0x80, WITH_BITMAP = 0x40;
    GribField f;

    const auto [product, grid0] = section(start + HEADER);
    f.parameter = static_cast<int>(product.number(9, 1));
    f.time      = timeOf(product);
    constexpr std::uint32_t GROUND = 1, PRESSURE_LEVEL = 100;
    const std::uint32_t     kind = product.number(10, 1);
    if (kind != GROUND && kind != PRESSURE_LEVEL) product.fail("the fields must be on pressure levels or on the ground");
    f.surface  = kind == GROUND;
    f.levelHpa = f.surface ? 0.0 : product.number(11, 2);
    const std::uint32_t flags = product.number(8, 1);
    if ((flags & WITH_GRID) == 0) product.fail("it has no description of the grid");

    const auto [grid, next] = section(grid0);
    constexpr double        MILLI = 1.0e-3;
    constexpr std::uint32_t UNKNOWN = 0xffff, TO_WEST = 0x80, TO_NORTH = 0x40, BY_COLUMNS = 0x20;
    if (grid.number(6, 1) != 0) grid.fail("the grid must be regular in latitude and longitude");
    f.columns = static_cast<int>(grid.number(7, 2));
    f.rows    = static_cast<int>(grid.number(9, 2));
    const double lat1 = MILLI * grid.withSign(11, 3), lon1 = MILLI * grid.withSign(14, 3);
    const double lat2 = MILLI * grid.withSign(18, 3);
    const std::uint32_t scan = grid.number(28, 1);
    if (f.columns < 2 || f.rows < 2 || grid.number(7, 2) == UNKNOWN) grid.fail("the grid needs at least 2 x 2 points");
    if ((scan & (TO_WEST | TO_NORTH | BY_COLUMNS)) != 0) grid.fail("the grid must go from the north-west by rows");
    const double lon2 = MILLI * grid.withSign(21, 3);
    f.northDeg   = lat1;
    f.westDeg    = lon1 > 180.0 ? lon1 - 360.0 : lon1;
    f.latStepDeg = (lat1 - lat2) / (f.rows - 1);
    f.lonStepDeg = (lon2 < lon1 ? lon2 + 360.0 - lon1 : lon2 - lon1) / (f.columns - 1);
    if (f.latStepDeg <= 0.0 || f.lonStepDeg <= 0.0) grid.fail("the grid has a wrong step");

    const std::size_t count = static_cast<std::size_t>(f.rows) * static_cast<std::size_t>(f.columns);
    std::size_t       dataAt = next;
    std::vector<bool> present(count, true);
    if ((flags & WITH_BITMAP) != 0) {
        const auto [map, after] = section(next);
        if (map.number(5, 2) != 0) map.fail("a predefined mask is not supported");
        for (std::size_t i = 0; i < count; ++i) present[i] = map.bit(7, i);
        dataAt = after;
    }

    const auto [data, end] = section(dataAt);
    if ((data.number(4, 1) >> 4U) != 0) data.fail("only simple packing is supported");
    const double        scale   = std::ldexp(1.0, static_cast<int>(data.withSign(5, 2)));
    const double        decimal = std::pow(10.0, -product.withSign(27, 2));
    const double        base    = ibmNumber(data, 7);
    const std::uint32_t bits    = data.number(11, 1);
    constexpr std::uint32_t MOST_BITS = 32;
    if (bits > MOST_BITS) data.fail("too many bits for a value");
    f.values.assign(count, std::numeric_limits<double>::quiet_NaN());
    std::size_t at = 0;
    for (std::size_t i = 0; i < count; ++i) {
        if (!present[i]) continue;
        std::uint64_t packed = 0;
        for (std::uint32_t taken = 0; taken < bits;) {
            const std::uint32_t offset = at % 8, part = std::min(8U - offset, bits - taken);
            const std::uint32_t byte = data.number(12 + at / 8, 1);
            packed = (packed << part) | ((byte >> (8U - offset - part)) & ((1U << part) - 1U));
            taken += part;
            at += part;
        }
        f.values[i] = (base + scale * static_cast<double>(packed)) * decimal;
    }
    return f;
}

} // namespace

std::vector<GribField> readGrib(const std::filesystem::path& file)
{
    std::ifstream in(file, std::ios::binary);
    if (!in.is_open()) throw IoException("Cannot open " + file.string());
    const std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const std::string                name = file.string();
    std::vector<GribField>           out;
    std::size_t                      at = 0;
    constexpr std::size_t            HEADER = 8;
    while (at + HEADER <= bytes.size()) {
        if (bytes[at] == 0) { ++at; continue; }       // filling between messages
        const Section head(bytes, at, HEADER, name);
        constexpr std::uint32_t GRIB = 0x47524942;
        if (head.number(1, 4) != GRIB) head.fail(out.empty() ? "it is not GRIB" : "it is damaged");
        if (head.number(8, 1) != 1) head.fail("only GRIB edition 1 is supported");
        const std::size_t length = head.number(5, 3);
        constexpr std::size_t SHORTEST = 60;
        if (length < SHORTEST || length > bytes.size() - at) head.fail("it is too short");
        out.push_back(message(bytes, at, length, name));
        at += length;
    }
    if (out.empty()) throw ParseException("No field in the GRIB file " + name);
    return out;
}

} // namespace loki::gnss
