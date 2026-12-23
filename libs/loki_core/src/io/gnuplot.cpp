/***************************************************************************************************
 LOKI - software development library

 (c) 2025 Michal Elias

 This file is part of the LOKI C++ library.

 This library is free software; you can redistribute it and/or modify it under the terms of the
 GNU General Public License as published by the Free Software Foundation; either version 3 of the
 License, or (at your option) any later version.

 This library is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without
 even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
 General Public License for more details.

 You should have received a copy of the GNU General Public License along with this program; if not,
 see <http://www.gnu.org/licenses>.
***************************************************************************************************/

#include "loki/io/gnuplot.hpp"

#include "loki/core/logger.hpp"

#include <cstdlib>
#include <string>
#include <utility>

using namespace loki;

namespace {

/// Environment variable with the command (path) that starts gnuplot.
constexpr const char* GNUPLOT_ENV_VAR = "LOKI_GNUPLOT";

/// Command used when LOKI_GNUPLOT is not set.
constexpr const char* GNUPLOT_DEFAULT = "gnuplot";

/// Start of the "gnuplot --version" output, e.g. "gnuplot 5.4 patchlevel 8".
constexpr const char* GNUPLOT_VERSION_PREFIX = "gnuplot";

/// gnuplot executable, quoted when the path contains a space.
std::string gnuplotExecutable()
{
    const char* env = std::getenv(GNUPLOT_ENV_VAR);
    std::string exe = (env != nullptr && *env != '\0') ? std::string(env)
                                                       : std::string(GNUPLOT_DEFAULT);
    if (exe.find(' ') != std::string::npos) {
        exe = "\"" + exe + "\"";
    }
    return exe;
}

FILE* openPipe(const std::string& cmd, const char* mode)
{
#ifdef _WIN32
    return _popen(cmd.c_str(), mode);
#else
    return popen(cmd.c_str(), mode);
#endif
}

void closePipe(FILE* pipe)
{
#ifdef _WIN32
    _pclose(pipe);
#else
    pclose(pipe);
#endif
}

/// Command line for popen(): gnuplot executable followed by args.
std::string commandLine(const std::string& args)
{
    std::string cmd = gnuplotExecutable() + args;
#ifdef _WIN32
    // cmd.exe /c removes the first and the last quote of a line that starts
    // with a quote; an extra pair keeps the quoted executable path intact.
    if (!cmd.empty() && cmd.front() == '"') {
        cmd = "\"" + cmd + "\"";
    }
#endif
    return cmd;
}

/// Runs "<gnuplot> --version" and checks that gnuplot answered.
bool probeGnuplot()
{
    FILE* pipe = openPipe(commandLine(" --version 2>&1"), "r");
    if (pipe == nullptr) {
        return false;
    }
    std::string out;
    char buf[256];
    while (std::fgets(buf, sizeof(buf), pipe) != nullptr) {
        out += buf;
    }
    closePipe(pipe);
    return out.rfind(GNUPLOT_VERSION_PREFIX, 0) == 0;
}

} // namespace

bool Gnuplot::isAvailable()
{
    static const bool available = [] {
        const bool found = probeGnuplot();
        if (!found) {
            Logger::instance().log(LogLevel::WARNING, "Gnuplot",
                "gnuplot not found (PATH or " + std::string(GNUPLOT_ENV_VAR)
                + ") - plots are skipped, CSV files and protocols are written.");
        }
        return found;
    }();
    return available;
}

Gnuplot::Gnuplot()
{
    if (!isAvailable()) {
        return;
    }
    m_pipe = openPipe(commandLine(""), "w");
    if (m_pipe == nullptr) {
        Logger::instance().log(LogLevel::WARNING, "Gnuplot",
                               "failed to open the gnuplot pipe - this plot is skipped.");
    }
}

Gnuplot::~Gnuplot() noexcept
{
    if (m_pipe) {
        // Ask gnuplot to exit cleanly before closing the pipe.
        std::fprintf(m_pipe, "exit\n");
        std::fflush(m_pipe);
        closePipe(m_pipe);
        m_pipe = nullptr;
    }
}

Gnuplot::Gnuplot(Gnuplot&& other) noexcept
    : m_pipe(other.m_pipe)
{
    other.m_pipe = nullptr;
}

Gnuplot& Gnuplot::operator=(Gnuplot&& other) noexcept
{
    if (this != &other) {
        // Release current resource first.
        if (m_pipe) {
            std::fprintf(m_pipe, "exit\n");
            std::fflush(m_pipe);
            closePipe(m_pipe);
        }
        m_pipe       = other.m_pipe;
        other.m_pipe = nullptr;
    }
    return *this;
}

void Gnuplot::send(const std::string& cmd)
{
    // No pipe: gnuplot is not available and plots are skipped (see isAvailable()).
    if (!m_pipe) {
        return;
    }

    if (std::fprintf(m_pipe, "%s\n", cmd.c_str()) < 0) {
        throw IoException(
            "Gnuplot::send(): failed to write command to gnuplot pipe: " + cmd);
    }

    std::fflush(m_pipe);
}

void Gnuplot::operator()(const std::string& cmd)
{
    send(cmd);
}

bool Gnuplot::isOpen() const noexcept
{
    return m_pipe != nullptr;
}
