#include <catch2/catch_test_macros.hpp>

#include <loki/core/exceptions.hpp>
#include <loki/io/csvTable.hpp>

#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

using loki::io::CsvTable;

namespace {

// CTest runs the test cases in parallel, so each one needs its own file name.
std::string written(const CsvTable& table, const std::string& name)
{
    const auto path = std::filesystem::temp_directory_path() / ("loki_test_csvTable_" + name + ".csv");
    table.write(path);
    std::stringstream text;
    {
        std::ifstream file(path);
        text << file.rdbuf();
    }
    std::filesystem::remove(path);
    return text.str();
}

} // namespace

TEST_CASE("CsvTable: columns of different length", "[csvTable]")
{
    CsvTable table;
    table.add("mjd", std::vector<double>{60000.0, 60000.5, 60001.0});
    table.addText("name", {"a", "b"});
    table.add("window", 30.0);
    CHECK(written(table, "lengths") == "mjd;name;window\n60000;a;30\n60000.5;b;\n60001;;\n");
}

TEST_CASE("CsvTable: NaN and delimiters in texts", "[csvTable]")
{
    CsvTable table;
    table.add("x", std::vector<double>{-std::numeric_limits<double>::quiet_NaN(), 0.1});
    table.addText("t", {"a;b", "c"});
    CHECK(written(table, "nan") == "x;t\nnan;a,b\n0.1;c\n");
}

TEST_CASE("CsvTable: path that is a folder throws IoException", "[csvTable]")
{
    CsvTable table;
    table.add("x", 1.0);
    CHECK_THROWS_AS(table.write(std::filesystem::temp_directory_path()), loki::IoException);
}
