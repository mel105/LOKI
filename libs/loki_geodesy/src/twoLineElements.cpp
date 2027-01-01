#include <loki/geodesy/twoLineElements.hpp>

#include <loki/core/exceptions.hpp>

#include <cctype>
#include <cmath>
#include <fstream>
#include <numbers>

using namespace loki;

namespace loki::geodesy {

namespace {

constexpr double      TO_RAD       = std::numbers::pi / 180.0;
constexpr std::size_t DATA_LENGTH  = 68;        // without the check sum
constexpr int         CENTURY_YEAR = 57;        // 57 - 99 = 1957 - 1999, 00 - 56 = 2000 - 2056

std::string trimmed(const std::string& text)
{
    const std::size_t a = text.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    return text.substr(a, text.find_last_not_of(" \t\r\n") - a + 1);
}

/// Number in the columns from, from + 1, ... (the first column of the line is 1).
double number(const std::string& line, std::size_t from, std::size_t length, const std::string& what,
              const std::string& where)
{
    const std::string text  = trimmed(line.substr(from - 1, length));
    std::size_t       used  = 0;
    double            value = 0.0;
    try {
        value = std::stod(text, &used);
    } catch (const std::exception&) {
        used = 0;
    }
    if (text.empty() || used != text.size() || !std::isfinite(value)) {
        throw ParseException(where + ": " + what + " '" + text + "' is not a number.");
    }
    return value;
}

/// Number like " 12345-4" = 0.12345e-4.
double implied(const std::string& line, std::size_t from, const std::string& what, const std::string& where)
{
    constexpr std::size_t SIGN_AND_DIGITS = 6, EXPONENT = 2;
    const std::string digits = trimmed(line.substr(from, SIGN_AND_DIGITS - 1));
    if (digits.empty()) return 0.0;
    const double sign     = line[from - 1] == '-' ? -1.0 : 1.0;
    const double mantissa = number("0." + digits, 1, digits.size() + 2, what, where);
    const double exponent = number(line, from + SIGN_AND_DIGITS, EXPONENT, what, where);
    return sign * mantissa * std::pow(10.0, exponent);
}

void checkLine(const std::string& line, char first, const std::string& where)
{
    if (line.size() < DATA_LENGTH || line[0] != first) {
        throw ParseException(where + ": line " + std::string(1, first) + " of the elements is not complete.");
    }
    if (line.size() == DATA_LENGTH) return;     // old elements without the check sum
    int sum = 0;
    for (std::size_t i = 0; i < DATA_LENGTH; ++i) {
        if (std::isdigit(static_cast<unsigned char>(line[i]))) sum += line[i] - '0';
        if (line[i] == '-') ++sum;
    }
    if (line[DATA_LENGTH] != static_cast<char>('0' + sum % 10)) {
        throw ParseException(where + ": line " + std::string(1, first)
                             + " of the elements has a wrong check sum, a character was changed.");
    }
}

} // namespace

TwoLineElements parseTle(const std::string& name, const std::string& line1, const std::string& line2,
                         const std::string& where)
{
    checkLine(line1, '1', where);
    checkLine(line2, '2', where);
    TwoLineElements t;
    t.number = trimmed(line1.substr(2, 5));
    if (t.number != trimmed(line2.substr(2, 5))) {
        throw ParseException(where + ": the lines belong to different satellites.");
    }
    t.name = name.empty() ? t.number : name;

    const int    two  = static_cast<int>(number(line1, 19, 2, "the year", where));
    const int    year = two < CENTURY_YEAR ? 2000 + two : 1900 + two;
    const double day  = number(line1, 21, 12, "the day of the year", where);
    constexpr double DAYS = 367.0;
    if (!(day >= 1.0 && day < DAYS)) throw ParseException(where + ": the day of the year must be 1 - 366.");
    JulianDate date = SkyTime({year, 1, 1, 0, 0, 0.0}, TimeScale::UTC).julianDate(TimeScale::UTC);
    date.day += std::floor(day) - 1.0;
    date.fraction = day - std::floor(day);
    t.epoch       = SkyTime::fromJulianDate(date, TimeScale::UTC);

    t.meanMotionRate  = number(line1, 34, 10, "the change of the mean motion", where);
    t.meanMotionRate2 = implied(line1, 45, "the second derivative of the mean motion", where);
    t.drag            = implied(line1, 54, "B*", where);
    t.inclination     = number(line2, 9, 8, "the inclination", where) * TO_RAD;
    t.node            = number(line2, 18, 8, "the node", where) * TO_RAD;
    std::string digits = line2.substr(26, 7);
    for (char& c : digits) {
        if (c == ' ') c = '0';
    }
    t.eccentricity = number("0." + digits, 1, digits.size() + 2, "the eccentricity", where);
    t.perigee      = number(line2, 35, 8, "the argument of perigee", where) * TO_RAD;
    t.meanAnomaly  = number(line2, 44, 8, "the mean anomaly", where) * TO_RAD;
    t.meanMotion   = number(line2, 53, 11, "the mean motion", where);
    if (!(t.meanMotion > 0.0)) throw ParseException(where + ": the mean motion must be positive.");
    return t;
}

std::vector<TwoLineElements> loadTles(const std::filesystem::path& path)
{
    std::ifstream file(path);
    if (!file.is_open()) throw FileNotFoundException("Cannot open '" + path.string() + "'");
    std::vector<TwoLineElements> out;
    std::string                  line, name, first;
    for (int number = 1; std::getline(file, line); ++number) {
        line = trimmed(line);
        if (line.empty() || line[0] == '#') continue;
        const std::string where  = path.filename().string() + ", line " + std::to_string(number);
        const bool        isData = line.size() >= DATA_LENGTH && line[1] == ' ';
        if (isData && line[0] == '1' && first.empty()) {
            first = line;
        } else if (!first.empty()) {
            out.push_back(parseTle(name, first, line, where));
            first.clear();
            name.clear();
        } else if (isData && line[0] == '2') {
            throw ParseException(where + ": line 1 of the elements is missing.");
        } else {
            name = line.rfind("0 ", 0) == 0 ? trimmed(line.substr(2)) : line;
        }
    }
    if (!first.empty()) throw ParseException(path.filename().string() + ": line 2 of the last elements is missing.");
    if (out.empty()) throw DataException("No two-line elements in " + path.filename().string() + ".");
    return out;
}

} // namespace loki::geodesy
