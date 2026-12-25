#pragma once

#include "loki/core/exceptions.hpp"

#include <cstdio>
#include <string>

namespace loki {

/**
 * @brief RAII wrapper around a gnuplot pipe.
 *
 * Opens a gnuplot process via popen() on construction and closes it cleanly
 * on destruction. All gnuplot commands are sent through send() or the
 * equivalent operator().
 *
 * When gnuplot cannot be started (not installed, not in PATH), the object is
 * created without a pipe and every command is ignored: the program logs one
 * warning, skips its plots and still writes its CSV files and protocols.
 *
 * The command that starts gnuplot is "gnuplot", or the value of the
 * environment variable LOKI_GNUPLOT when it is set (full path to the
 * executable, e.g. C:/msys64/ucrt64/bin/gnuplot.exe).
 *
 * Usage example:
 * @code
 *   loki::Gnuplot gp;
 *   gp("set terminal png");
 *   gp("set output 'out.png'");
 *   gp("plot 'data.dat' u 1:2 w l");
 * @endcode
 *
 * @throws loki::IoException if a command cannot be written to an open pipe.
 */
class Gnuplot {
public:

    /**
     * @brief Opens a gnuplot pipe, or creates an inactive object when gnuplot
     *        is not available (see isAvailable()). Does not throw for a
     *        missing gnuplot.
     */
    Gnuplot();

    /**
     * @brief Closes the gnuplot pipe.
     *
     * Sends the "exit" command to gnuplot before closing. Never throws.
     */
    ~Gnuplot() noexcept;

    // Non-copyable, movable
    Gnuplot(const Gnuplot&)            = delete;
    Gnuplot& operator=(const Gnuplot&) = delete;
    Gnuplot(Gnuplot&&)                 noexcept;
    Gnuplot& operator=(Gnuplot&&)      noexcept;

    /**
     * @brief Sends a single gnuplot command followed by a newline.
     *
     * Does nothing when the object has no pipe (gnuplot not available).
     *
     * @param cmd Gnuplot command string (without trailing newline).
     * @throws IoException if writing to the open pipe fails.
     */
    void send(const std::string& cmd);

    /**
     * @brief Syntactic sugar for send().
     *
     * @param cmd Gnuplot command string.
     * @throws IoException if writing to the open pipe fails.
     */
    void operator()(const std::string& cmd);

    /**
     * @brief Returns true if the gnuplot pipe is open and ready.
     */
    [[nodiscard]] bool isOpen() const noexcept;

    /**
     * @brief Returns true if gnuplot can be started.
     *
     * Runs "gnuplot --version" once per process and caches the result. The
     * first call that finds gnuplot missing logs a warning.
     */
    [[nodiscard]] static bool isAvailable();

private:

    FILE* m_pipe{nullptr};  ///< Pipe to the gnuplot process.
};

} // namespace loki
