#include <loki/geodesy/geodeticGrid.hpp>

#include <loki/core/exceptions.hpp>

#include <zlib.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <map>

using namespace loki;

namespace loki::geodesy {

namespace {

using Bytes = std::vector<std::uint8_t>;

// TIFF tags
constexpr std::uint32_t TAG_WIDTH          = 256;
constexpr std::uint32_t TAG_HEIGHT         = 257;
constexpr std::uint32_t TAG_BITS           = 258;
constexpr std::uint32_t TAG_COMPRESSION    = 259;
constexpr std::uint32_t TAG_STRIP_OFFSETS  = 273;
constexpr std::uint32_t TAG_BANDS          = 277;
constexpr std::uint32_t TAG_ROWS_PER_STRIP = 278;
constexpr std::uint32_t TAG_STRIP_SIZES    = 279;
constexpr std::uint32_t TAG_PLANAR         = 284;
constexpr std::uint32_t TAG_PREDICTOR      = 317;
constexpr std::uint32_t TAG_TILE_WIDTH     = 322;
constexpr std::uint32_t TAG_TILE_HEIGHT    = 323;
constexpr std::uint32_t TAG_TILE_OFFSETS   = 324;
constexpr std::uint32_t TAG_TILE_SIZES     = 325;
constexpr std::uint32_t TAG_SAMPLE_FORMAT  = 339;
constexpr std::uint32_t TAG_PIXEL_SCALE    = 33550;
constexpr std::uint32_t TAG_TIE_POINT      = 33922;
constexpr std::uint32_t TAG_GEO_KEYS       = 34735;

constexpr std::uint32_t TYPE_SHORT  = 3;
constexpr std::uint32_t TYPE_LONG   = 4;
constexpr std::uint32_t TYPE_DOUBLE = 12;

constexpr std::uint32_t COMPRESSION_NONE    = 1;
constexpr std::uint32_t COMPRESSION_LZW     = 5;
constexpr std::uint32_t COMPRESSION_DEFLATE = 8;
constexpr std::uint32_t PREDICTOR_NONE      = 1;
constexpr std::uint32_t PREDICTOR_FLOAT     = 3;
constexpr std::uint32_t PLANAR_SEPARATE     = 2;
constexpr std::uint32_t FORMAT_FLOAT        = 3;
constexpr std::uint32_t FLOAT_BITS          = 32;
constexpr std::size_t   FLOAT_BYTES         = 4;
constexpr std::uint32_t KEY_RASTER_TYPE     = 1025;
constexpr std::uint32_t RASTER_AREA         = 1;

constexpr std::uint32_t MAX_SIDE    = 20000;     // a larger size means a damaged file
constexpr std::uint32_t MAX_BANDS   = 8;
constexpr double        NO_DATA     = -9999.0;
constexpr double        EDGE_CELLS  = 1.0e-6;    // rounding at the border of the grid

/// Little-endian TIFF file with the tags of its first image.
class TiffFile {
public:
    TiffFile(Bytes data, std::string name) : m_data(std::move(data)), m_name(std::move(name))
    {
        if (m_data.size() < 8 || m_data[0] != 'I' || m_data[1] != 'I' || _unsigned(2, 2) != 42) {
            fail("it is not a little-endian TIFF file");
        }
        const std::size_t directory = _unsigned(4, 4);
        const std::size_t count     = _unsigned(directory, 2);
        for (std::size_t i = 0; i < count; ++i) {
            const std::size_t entry = directory + 2 + 12 * i;
            m_entries[static_cast<std::uint32_t>(_unsigned(entry, 2))] = entry;
        }
    }

    [[noreturn]] void fail(const std::string& reason) const
    {
        throw ParseException("Grid " + m_name + " cannot be read: " + reason + ".");
    }

    [[nodiscard]] bool has(std::uint32_t tag) const { return m_entries.contains(tag); }

    /// Values of a tag; one element with the default when the tag is missing.
    [[nodiscard]] std::vector<double> numbers(std::uint32_t tag, double missing = 0.0) const
    {
        const auto it = m_entries.find(tag);
        if (it == m_entries.end()) return {missing};
        const std::uint64_t type  = _unsigned(it->second + 2, 2);
        const std::size_t   count = _unsigned(it->second + 4, 4);
        const std::size_t   size  = type == TYPE_SHORT ? 2 : type == TYPE_LONG ? 4
                                    : type == TYPE_DOUBLE ? 8 : 0;
        if (size == 0 || count == 0 || count > m_data.size()) {
            fail("tag " + std::to_string(tag) + " is not a number");
        }
        const std::size_t   start = count * size <= 4 ? it->second + 8 : _unsigned(it->second + 8, 4);
        std::vector<double> values;
        for (std::size_t i = 0; i < count; ++i) {
            const std::uint64_t raw = _unsigned(start + i * size, size);
            values.push_back(type == TYPE_DOUBLE ? std::bit_cast<double>(raw)
                                                 : static_cast<double>(raw));
        }
        return values;
    }

    [[nodiscard]] std::uint32_t integer(std::uint32_t tag, std::uint32_t missing = 0) const
    {
        return static_cast<std::uint32_t>(numbers(tag, missing).front());
    }

    [[nodiscard]] Bytes bytes(std::size_t offset, std::size_t count) const
    {
        if (offset > m_data.size() || count > m_data.size() - offset) fail("it is truncated");
        const auto first = m_data.begin() + static_cast<std::ptrdiff_t>(offset);
        return Bytes(first, first + static_cast<std::ptrdiff_t>(count));
    }

private:
    Bytes                                m_data;
    std::string                          m_name;
    std::map<std::uint32_t, std::size_t> m_entries;

    [[nodiscard]] std::uint64_t _unsigned(std::size_t offset, std::size_t size) const
    {
        if (offset > m_data.size() || size > m_data.size() - offset) fail("it is truncated");
        std::uint64_t v = 0;
        for (std::size_t i = size; i-- > 0;) v = (v << 8) | m_data[offset + i];
        return v;
    }
};

/// TIFF variant of LZW: codes from the highest bit, the width grows one code early.
Bytes decodeLzw(const Bytes& in, std::size_t size, const TiffFile& file)
{
    constexpr std::uint32_t CLEAR = 256, END = 257, FIRST = 258, MAX_CODES = 4096;
    constexpr int           MIN_WIDTH = 9, MAX_WIDTH = 12;

    // Every table entry is a piece of the output: its start and length.
    std::vector<std::pair<std::size_t, std::size_t>> table(MAX_CODES);
    Bytes         out;
    std::uint32_t next = FIRST, buffer = 0;
    int           width = MIN_WIDTH, bits = 0;
    std::size_t   previousStart = 0, previousLength = 0;
    out.reserve(size);

    for (const std::uint8_t byte : in) {
        buffer = (buffer << 8) | byte;
        bits += 8;
        if (bits < width) continue;
        bits -= width;
        const std::uint32_t code = (buffer >> bits) & ((1U << width) - 1U);
        if (code == END) break;
        if (code == CLEAR) {
            next = FIRST;
            width = MIN_WIDTH;
            previousLength = 0;
            continue;
        }
        const std::size_t start = out.size();
        if (code < CLEAR) {
            out.push_back(static_cast<std::uint8_t>(code));
        } else if (code < next) {
            const auto [from, length] = table[code];
            for (std::size_t i = 0; i < length; ++i) out.push_back(out[from + i]);
        } else if (code == next && previousLength > 0) {
            for (std::size_t i = 0; i < previousLength; ++i) out.push_back(out[previousStart + i]);
            out.push_back(out[previousStart]);
        } else {
            file.fail("its LZW data are damaged");
        }
        // The previous string is followed by the first byte of this one.
        if (previousLength > 0 && next < MAX_CODES) table[next++] = {previousStart, previousLength + 1};
        previousStart  = start;
        previousLength = out.size() - start;
        if (next + 1 >= (1U << width) && width < MAX_WIDTH) ++width;
    }
    return out;
}

Bytes decompress(const Bytes& in, std::uint32_t compression, std::size_t size, const TiffFile& file)
{
    if (compression == COMPRESSION_NONE) return in;
    if (compression == COMPRESSION_LZW) return decodeLzw(in, size, file);
    if (compression != COMPRESSION_DEFLATE) file.fail("its compression is not supported");
    Bytes out(size);
    auto  length = static_cast<uLongf>(size);
    if (uncompress(out.data(), &length, in.data(), static_cast<uLong>(in.size())) != Z_OK) {
        file.fail("its deflate data are damaged");
    }
    out.resize(length);
    return out;
}

/// Floating point predictor: bytes of one row as differences, the highest bytes first.
void undoPredictor(Bytes& data, std::size_t rowBytes, std::size_t samplesPerPixel)
{
    const std::size_t count = rowBytes / FLOAT_BYTES;
    Bytes             row(rowBytes);
    for (std::size_t r = 0; r + rowBytes <= data.size(); r += rowBytes) {
        for (std::size_t i = samplesPerPixel; i < rowBytes; ++i) {
            data[r + i] = static_cast<std::uint8_t>(data[r + i] + data[r + i - samplesPerPixel]);
        }
        for (std::size_t i = 0; i < count; ++i) {
            for (std::size_t b = 0; b < FLOAT_BYTES; ++b) {
                row[i * FLOAT_BYTES + b] = data[r + (FLOAT_BYTES - 1 - b) * count + i];
            }
        }
        std::copy(row.begin(), row.end(), data.begin() + static_cast<std::ptrdiff_t>(r));
    }
}

float floatAt(const Bytes& data, std::size_t offset)
{
    std::uint32_t v = 0;
    for (std::size_t i = FLOAT_BYTES; i-- > 0;) v = (v << 8) | data[offset + i];
    return std::bit_cast<float>(v);
}

/// Parabola through the values at 0, 1 and 2.
double quadratic(double t, const std::array<double, 3>& f)
{
    const double d0 = f[1] - f[0];
    const double d1 = f[2] - f[1];
    return f[0] + t * d0 + 0.5 * t * (t - 1.0) * (d1 - d0);
}

} // namespace

GeodeticGrid::GeodeticGrid(const std::filesystem::path& path)
    : m_name(path.filename().string())
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream.is_open()) throw FileNotFoundException("Grid not found: " + path.string());
    const TiffFile file(Bytes(std::istreambuf_iterator<char>(stream), {}), m_name);

    m_width  = file.integer(TAG_WIDTH);
    m_height = file.integer(TAG_HEIGHT);
    m_bands  = file.integer(TAG_BANDS, 1);
    if (m_width < 3 || m_height < 3 || m_width > MAX_SIDE || m_height > MAX_SIDE || m_bands < 1
        || m_bands > MAX_BANDS) {
        file.fail("its size is not valid");
    }
    if (file.integer(TAG_BITS) != FLOAT_BITS || file.integer(TAG_SAMPLE_FORMAT, 1) != FORMAT_FLOAT) {
        file.fail("the values are not 32-bit floating point numbers");
    }
    const std::uint32_t predictor = file.integer(TAG_PREDICTOR, PREDICTOR_NONE);
    if (predictor != PREDICTOR_NONE && predictor != PREDICTOR_FLOAT) {
        file.fail("its predictor is not supported");
    }

    const std::vector<double> scale = file.numbers(TAG_PIXEL_SCALE);
    const std::vector<double> tie   = file.numbers(TAG_TIE_POINT);
    if (scale.size() < 2 || tie.size() < 6 || !(scale[0] > 0.0) || !(scale[1] > 0.0)) {
        file.fail("it has no position");
    }
    m_stepX = scale[0];
    m_stepY = scale[1];
    m_west  = tie[3] - tie[0] * m_stepX;
    m_north = tie[4] + tie[1] * m_stepY;
    const std::vector<double> keys = file.numbers(TAG_GEO_KEYS);
    for (std::size_t i = 4; i + 3 < keys.size(); i += 4) {
        if (keys[i] == KEY_RASTER_TYPE && keys[i + 3] == RASTER_AREA) {
            m_west  += 0.5 * m_stepX;      // the value belongs to the middle of a cell
            m_north -= 0.5 * m_stepY;
        }
    }

    // A strip is a tile as wide as the grid.
    const bool        tiled      = file.has(TAG_TILE_WIDTH);
    const std::size_t tileWidth  = tiled ? file.integer(TAG_TILE_WIDTH) : m_width;
    const std::size_t tileHeight =
        tiled ? file.integer(TAG_TILE_HEIGHT)
              : std::min<std::size_t>(m_height, file.integer(TAG_ROWS_PER_STRIP, MAX_SIDE));
    const std::vector<double> offsets = file.numbers(tiled ? TAG_TILE_OFFSETS : TAG_STRIP_OFFSETS);
    const std::vector<double> sizes   = file.numbers(tiled ? TAG_TILE_SIZES : TAG_STRIP_SIZES);
    if (tileWidth < 1 || tileHeight < 1 || tileWidth > MAX_SIDE || tileHeight > MAX_SIDE) {
        file.fail("its tiles are not valid");
    }
    const bool        separate = m_bands > 1 && file.integer(TAG_PLANAR, 1) == PLANAR_SEPARATE;
    const std::size_t planes   = separate ? m_bands : 1;
    const std::size_t samples  = separate ? 1 : m_bands;
    const std::size_t across   = (m_width + tileWidth - 1) / tileWidth;
    const std::size_t down     = (m_height + tileHeight - 1) / tileHeight;
    if (offsets.size() != planes * across * down || sizes.size() != offsets.size()) {
        file.fail("the number of its tiles is not valid");
    }

    m_values.resize(m_bands * m_width * m_height);
    const std::size_t rowBytes = tileWidth * samples * FLOAT_BYTES;
    for (std::size_t t = 0; t < offsets.size(); ++t) {
        const std::size_t plane = t / (across * down);
        const std::size_t top   = (t / across) % down * tileHeight;
        const std::size_t left  = t % across * tileWidth;
        const std::size_t rows  = std::min(tileHeight, m_height - top);
        Bytes data = decompress(file.bytes(static_cast<std::size_t>(offsets[t]),
                                           static_cast<std::size_t>(sizes[t])),
                                file.integer(TAG_COMPRESSION, COMPRESSION_NONE),
                                rowBytes * tileHeight, file);
        if (data.size() < rowBytes * rows) file.fail("a tile is too short");
        if (predictor == PREDICTOR_FLOAT) undoPredictor(data, rowBytes, samples);
        for (std::size_t r = 0; r < rows; ++r) {
            for (std::size_t c = 0; c < std::min(tileWidth, m_width - left); ++c) {
                for (std::size_t s = 0; s < samples; ++s) {
                    m_values[((plane + s) * m_height + top + r) * m_width + left + c] =
                        floatAt(data, r * rowBytes + (c * samples + s) * FLOAT_BYTES);
                }
            }
        }
    }
}

GeodeticGrid::Cell GeodeticGrid::_locate(double x, double y) const
{
    const double column = (x - m_west) / m_stepX;
    const double row    = (m_north - y) / m_stepY;
    const auto   right  = static_cast<double>(m_width - 1);
    const auto   bottom = static_cast<double>(m_height - 1);
    if (!(column >= -EDGE_CELLS && column <= right + EDGE_CELLS && row >= -EDGE_CELLS
          && row <= bottom + EDGE_CELLS)) {
        throw DataException("The point is outside the area of the grid " + m_name + ".");
    }
    return {std::clamp(column, 0.0, right), std::clamp(row, 0.0, bottom)};
}

double GeodeticGrid::_node(std::size_t column, std::size_t row, std::size_t band) const
{
    const double v = m_values.at((band * m_height + row) * m_width + column);
    if (!std::isfinite(v) || v == NO_DATA) {
        throw DataException("The grid " + m_name + " has no value at the point.");
    }
    return v;
}

double GeodeticGrid::bilinear(double x, double y, std::size_t band) const
{
    const Cell        cell = _locate(x, y);
    const std::size_t i    = std::min(m_width - 2, static_cast<std::size_t>(cell.column));
    const std::size_t j    = std::min(m_height - 2, static_cast<std::size_t>(cell.row));
    const double      u    = cell.column - static_cast<double>(i);
    const double      v    = cell.row - static_cast<double>(j);
    return (1.0 - v) * ((1.0 - u) * _node(i, j, band) + u * _node(i + 1, j, band))
           + v * ((1.0 - u) * _node(i, j + 1, band) + u * _node(i + 1, j + 1, band));
}

double GeodeticGrid::biquadratic(double x, double y, std::size_t band) const
{
    const Cell cell  = _locate(x, y);
    const auto first = [](double position, std::size_t size) {
        const auto nearest = static_cast<std::size_t>(std::lround(position));
        return std::clamp<std::size_t>(nearest, 1, size - 2) - 1;
    };
    const std::size_t     i = first(cell.column, m_width);
    const std::size_t     j = first(cell.row, m_height);
    std::array<double, 3> rows{};
    for (std::size_t r = 0; r < rows.size(); ++r) {
        rows[r] = quadratic(cell.column - static_cast<double>(i),
                            {_node(i, j + r, band), _node(i + 1, j + r, band),
                             _node(i + 2, j + r, band)});
    }
    return quadratic(cell.row - static_cast<double>(j), rows);
}

std::filesystem::path findGrid(const std::string& name)
{
    std::vector<std::filesystem::path> folders;
    if (const char* root = std::getenv("LOKI_ROOT"); root != nullptr && *root != '\0') {
        folders.push_back(std::filesystem::path(root) / "data" / "grids");
    }
#ifdef LOKI_SOURCE_DIR
    folders.push_back(std::filesystem::path(LOKI_SOURCE_DIR) / "data" / "grids");
#endif
    std::string     tried;
    std::error_code ec;
    for (const auto& folder : folders) {
        if (std::filesystem::is_regular_file(folder / name, ec)) return folder / name;
        tried += "\n  " + (folder / name).string();
    }
    throw FileNotFoundException("The official grid " + name + " is missing. Run cmake again with an "
                                "internet connection, it downloads the grids. Tried:" + tried);
}

} // namespace loki::geodesy
