// comic_log.cpp - separate, always-on log for Comic_dll.
#include "comic_log.h"

#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

namespace {

HANDLE g_file = INVALID_HANDLE_VALUE;
CRITICAL_SECTION g_lock;
bool g_lockInitialized = false;

void WriteRaw(const char* text, size_t length) {
    if (g_file == INVALID_HANDLE_VALUE || !text || !length)
        return;
    DWORD written = 0;
    WriteFile(g_file, text, static_cast<DWORD>(length), &written, nullptr);
    FlushFileBuffers(g_file);
}

} // namespace

void ComicLogOpen(const char* directory) {
    if (g_file != INVALID_HANDLE_VALUE)
        return;
    char path[MAX_PATH] = {};
    if (directory && directory[0])
        _snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\comic_log.txt", directory);
    else
        strncpy_s(path, sizeof(path), "comic_log.txt", _TRUNCATE);

    g_file = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
    if (g_file == INVALID_HANDLE_VALUE)
        return;
    InitializeCriticalSection(&g_lock);
    g_lockInitialized = true;

    SYSTEMTIME now = {};
    GetLocalTime(&now);
    char header[512] = {};
    _snprintf_s(header, sizeof(header), _TRUNCATE,
                "=== Comic_dll log %04u-%02u-%02u %02u:%02u:%02u ===\r\nfile=%s\r\n",
                now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond, path);
    WriteRaw(header, strlen(header));
}

void ComicLogClose() {
    if (g_file != INVALID_HANDLE_VALUE) {
        CloseHandle(g_file);
        g_file = INVALID_HANDLE_VALUE;
    }
    if (g_lockInitialized) {
        DeleteCriticalSection(&g_lock);
        g_lockInitialized = false;
    }
}

void ComicWriteLog(const char* format, ...) {
    if (g_file == INVALID_HANDLE_VALUE || !format)
        return;
    char message[1024] = {};
    va_list args;
    va_start(args, format);
    _vsnprintf_s(message, sizeof(message), _TRUNCATE, format, args);
    va_end(args);

    SYSTEMTIME now = {};
    GetLocalTime(&now);
    char line[1200] = {};
    _snprintf_s(line, sizeof(line), _TRUNCATE, "[%02u:%02u:%02u.%03u] %s\r\n",
                now.wHour, now.wMinute, now.wSecond, now.wMilliseconds, message);

    if (g_lockInitialized)
        EnterCriticalSection(&g_lock);
    WriteRaw(line, strlen(line));
    if (g_lockInitialized)
        LeaveCriticalSection(&g_lock);
}
