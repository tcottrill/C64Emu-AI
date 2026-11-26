// -----------------------------------------------------------------------------
// Game Engine Alpha - Generic Module
// Generic component or utility file for the Game Engine Alpha project. This
// file may contain helpers, shared utilities, or subsystems that integrate
// seamlessly with the engine's rendering, audio, and gameplay frameworks.
//
// Integration:
//   This library is part of the **Game Engine Alpha** project and is tightly
//   integrated with its texture management, logging, and math utility systems.
//
// Usage:
//   Include this module where needed. It is designed to work as a building block
//   for engine subsystems such as rendering, input, audio, or game logic.
//
// License:
//   This program is free software: you can redistribute it and/or modify
//   it under the terms of the GNU General Public License as published by
//   the Free Software Foundation, either version 3 of the License, or
//   (at your option) any later version.
//
//   This program is distributed in the hope that it will be useful,
//   but WITHOUT ANY WARRANTY; without even the implied warranty of
//   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
//   GNU General Public License for more details.
//
//   You should have received a copy of the GNU General Public License
//   along with this program. If not, see <https://www.gnu.org/licenses/>.
//
// -----------------------------------------------------------------------------


#pragma once
#ifndef SYS_LOG_H
#define SYS_LOG_H

#include <string>
#define LOG_WARN(...) LOG_INFO(__VA_ARGS__)

#define LOG_WITH_TIMESTAMP

namespace Log {

    enum class Level {
        Debug = 0,
        Info = 1,
        Error = 2,
        Off = 3
    };

    // Initializes logging and starts the background thread.
    // Returns false if the log file could not be opened.
    bool open(const std::string& filename);

    // Flushes and shuts down logging.
    void close();

    // Writes a formatted log message at the specified level with source info.
    void write(Level level,
        const char* file,
        const char* function,
        int line,
        const char* format, ...);

    // Change the minimum level of messages to log.
    void setLevel(Level level);

    // Enable or disable mirroring messages to the console.
    void setConsoleOutputEnabled(bool enabled);
}

// Logging macros
#define LogOpen(f) Log::open(f)
#define LogClose() Log::close()
#define LOG_DEBUG(fmt, ...) Log::write(Log::Level::Debug, __FILE__, __func__, __LINE__, fmt, ##__VA_ARGS__)
#define LOG_INFO(fmt, ...)  Log::write(Log::Level::Info,  __FILE__, __func__, __LINE__, fmt, ##__VA_ARGS__)
#define LOG_ERROR(fmt, ...) Log::write(Log::Level::Error, __FILE__, __func__, __LINE__, fmt, ##__VA_ARGS__)

#endif // SYS_LOG_H
