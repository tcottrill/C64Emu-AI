#include "sys_log.h"

#include <cstdarg>                 // va_list, va_start, va_end
#include <cstdio>                  // std::fopen, std::fputs, std::fflush, std::vsnprintf
#include <cstring>                 // std::strrchr
#ifdef LOG_WITH_TIMESTAMP
#include <ctime>                 // std::time, localtime_r/localtime_s, std::strftime
#endif
#include <string>                  // std::string
#include <sstream>                 // std::ostringstream
#include <mutex>                   // std::mutex, std::lock_guard
#include <condition_variable>      // std::condition_variable
#include <queue>                   // std::queue
#include <thread>                  // std::thread
#include <atomic>                  // std::atomic
#include <iostream>                // std::cout

#ifdef _WIN32
#include <windows.h>             // console colors
#endif

// Portable fopen that avoids MSVC "secure" warnings and works on Linux.
static FILE* portable_fopen(const char* path, const char* mode)
{
#ifdef _MSC_VER
    FILE* f = nullptr;
    return (fopen_s(&f, path, mode) == 0) ? f : nullptr;
#else
    return std::fopen(path, mode);
#endif
}


namespace {

    // Base name helper for both slash styles.
    const char* baseName(const char* path) {
        if (!path) return "";
        const char* s1 = std::strrchr(path, '/');
        const char* s2 = std::strrchr(path, '\\');
        const char* s = (s1 && s2) ? (s1 > s2 ? s1 : s2) : (s1 ? s1 : s2);
        return s ? s + 1 : path;
    }

#ifdef _WIN32
    static WORD levelToColorWin(Log::Level level) {
        switch (level) {
        case Log::Level::Debug: return FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE;
        case Log::Level::Info:  return FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE | FOREGROUND_INTENSITY;
        case Log::Level::Error: return FOREGROUND_RED | FOREGROUND_INTENSITY;
        default:                return FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE;
        }
    }
#else
    const char* levelToAnsi(Log::Level level) {
        switch (level) {
        case Log::Level::Debug: return "\033[0m";   // reset
        case Log::Level::Info:  return "\033[97m";  // bright white
        case Log::Level::Error: return "\033[91m";  // bright red
        default:                return "\033[0m";
        }
    }
#endif

    const char* levelToString(Log::Level level) {
        switch (level) {
        case Log::Level::Debug: return "DEBUG";
        case Log::Level::Info:  return "INFO ";
        case Log::Level::Error: return "ERROR";
        default:                return "UNKNOWN";
        }
    }

    std::string currentTimeString() {
        std::time_t now = std::time(nullptr);
        char buf[32] = { 0 };
#if defined(_WIN32)
        struct tm ti;
        localtime_s(&ti, &now);
        std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &ti);
#else
        struct tm ti;
        localtime_r(&now, &ti);
        std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S", &ti);
#endif
        return buf;
    }

    // State guarded by mutexes where needed.
    FILE* g_stream = nullptr;

    std::mutex g_configMutex;
    Log::Level g_minLevel = Log::Level::Debug;
    bool g_consoleOutput = true;

    struct Msg {
        std::string text;
        Log::Level level;
    };

    std::mutex g_queueMutex;
    std::condition_variable g_queueCV;
    std::queue<Msg> g_queue;
    std::thread g_thread;
    std::atomic<bool> g_running{ false };

    void enqueueMessage(Msg&& m) {
        {
            std::lock_guard<std::mutex> lock(g_queueMutex);
            g_queue.push(std::move(m));
        }
        g_queueCV.notify_one();
    }

    void logWorker() {
        for (;;) {
            std::unique_lock<std::mutex> lock(g_queueMutex);
            g_queueCV.wait(lock, [] { return !g_queue.empty() || !g_running.load(); });

            if (!g_running.load() && g_queue.empty())
                break;

            Msg m = std::move(g_queue.front());
            g_queue.pop();
            lock.unlock();

            // Write to file
            if (g_stream) {
                std::fputs(m.text.c_str(), g_stream);
                std::fflush(g_stream);
            }

            // Optional console output with color
            if (g_consoleOutput) {
#ifdef _WIN32
                HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
                CONSOLE_SCREEN_BUFFER_INFO info;
                WORD orig = 0;
                if (h && GetConsoleScreenBufferInfo(h, &info)) {
                    orig = info.wAttributes;
                    SetConsoleTextAttribute(h, levelToColorWin(m.level));
                }
                std::cout << m.text;
                if (orig) SetConsoleTextAttribute(h, orig);
#else
                std::cout << levelToAnsi(m.level) << m.text << "\033[0m";
#endif
            }
        }
    }

} // anonymous

namespace Log {

    bool open(const std::string& filename) {
        std::lock_guard<std::mutex> lock(g_configMutex);

        // Close any prior stream (worker thread keeps running; it will use the new stream).
        if (g_stream) {
            std::fflush(g_stream);
            std::fclose(g_stream);
            g_stream = nullptr;
        }

        // Portable open (text mode). Use "a" for append if desired.
        g_stream = portable_fopen(filename.c_str(), "w");
        if (!g_stream) {
            return false;
        }

        // Start worker thread if not already running.
        if (!g_running.load()) {
            g_running = true;
            g_thread = std::thread(logWorker);
        }

        return true;
    }

    void close() {
        {
            std::lock_guard<std::mutex> lock(g_configMutex);
            if (!g_running.load())
                return;
            g_running = false;
        }

        g_queueCV.notify_all();
        if (g_thread.joinable())
            g_thread.join();

        // Drain any remaining messages.
        {
            std::lock_guard<std::mutex> lock(g_queueMutex);
            while (!g_queue.empty()) {
                const Msg& m = g_queue.front();
                if (g_stream) {
                    std::fputs(m.text.c_str(), g_stream);
                }
                if (g_consoleOutput) {
#ifdef _WIN32
                    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
                    CONSOLE_SCREEN_BUFFER_INFO info;
                    WORD orig = 0;
                    if (h && GetConsoleScreenBufferInfo(h, &info)) {
                        orig = info.wAttributes;
                        SetConsoleTextAttribute(h, levelToColorWin(m.level));
                    }
                    std::cout << m.text;
                    if (orig) SetConsoleTextAttribute(h, orig);
#else
                    std::cout << levelToAnsi(m.level) << m.text << "\033[0m";
#endif
                }
                g_queue.pop();
            }
        }

        if (g_stream) {
            std::fflush(g_stream);
            std::fclose(g_stream);
            g_stream = nullptr;
        }
    }

    void setLevel(Level level) {
        std::lock_guard<std::mutex> lock(g_configMutex);
        g_minLevel = level;
    }

    void setConsoleOutputEnabled(bool enabled) {
        std::lock_guard<std::mutex> lock(g_configMutex);
        g_consoleOutput = enabled;
#ifdef _WIN32
        // If desired, you could AllocConsole() here when enabling.
        // Left out to avoid forcing a console in GUI apps.
#endif
    }

    void write(Level level,
        const char* file,
        const char* function,
        int line,
        const char* format, ...)
    {
        // Fast path level check.
        {
            std::lock_guard<std::mutex> lock(g_configMutex);
            if (level < g_minLevel)
                return;
        }

        if (!format) {
            return; // nothing to format
        }

        constexpr size_t kMax = 2048;
        char formatted[kMax];

        va_list args;
        va_start(args, format);
        int n = std::vsnprintf(formatted, kMax, format, args);
        va_end(args); // <-- only once

        // Ensure NUL on error or truncation.
        if (n < 0) {
            formatted[0] = '\0';
        }
        else if (static_cast<size_t>(n) >= kMax) {
            formatted[kMax - 1] = '\0';
        }

        std::ostringstream oss;
#ifdef LOG_WITH_TIMESTAMP
        oss << "[" << currentTimeString() << "] ";
#endif
        const char* base = baseName(file);
        oss << levelToString(level) << " ("
            << (base ? base : "") << ":" << line << " "
            << (function ? function : "") << ") - "
            << formatted << "\n";

        enqueueMessage(Msg{ oss.str(), level });
    }


} // namespace Log
