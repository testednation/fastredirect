#include "fastredirect/common.h"
#include <cstdarg>
#include <cstdio>

namespace fr {

namespace {
Mutex g_log_mutex;
HANDLE g_log_file = INVALID_HANDLE_VALUE;
LogLevel g_log_level = LogLevel::Info;

const char* level_tag(LogLevel lv) {
    switch (lv) {
        case LogLevel::Debug: return "DBG";
        case LogLevel::Info: return "INF";
        case LogLevel::Warn: return "WRN";
        case LogLevel::Error: return "ERR";
        case LogLevel::Off: return "OFF";
    }
    return "???";
}
} // namespace

void log_init(const std::wstring& log_file_path, LogLevel min_level) {
    LockGuard lock(g_log_mutex);
    g_log_level = min_level;
    if (g_log_file != INVALID_HANDLE_VALUE) {
        CloseHandle(g_log_file);
        g_log_file = INVALID_HANDLE_VALUE;
    }
    if (!log_file_path.empty()) {
        g_log_file = CreateFileW(log_file_path.c_str(), FILE_APPEND_DATA,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                 OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    }
}

void log_set_level(LogLevel min_level) {
    LockGuard lock(g_log_mutex);
    g_log_level = min_level;
}

void log_msg(LogLevel level, const char* component, const char* fmt, ...) {
    if (level < g_log_level || g_log_level == LogLevel::Off) return;

    char msg[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);

    SYSTEMTIME st = {};
    GetLocalTime(&st);

    char line[1280];
    int n = std::snprintf(line, sizeof(line), "[%02u:%02u:%02u.%03u][%s][%lu][%s] %s\r\n",
                          st.wHour, st.wMinute, st.wSecond, st.wMilliseconds,
                          level_tag(level), static_cast<unsigned long>(GetCurrentProcessId()),
                          component ? component : "core", msg);
    if (n <= 0) return;

    OutputDebugStringA(line);

    LockGuard lock(g_log_mutex);
    if (g_log_file != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(g_log_file, line, static_cast<DWORD>(n), &written, nullptr);
    }
}

} // namespace fr
