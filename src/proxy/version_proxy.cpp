// Drop-in version.dll proxy wrapper (XP through Win11, x86 and x64)
// Forwards all 17 Win32 version.dll exports to real %SystemRoot%\System32\version.dll
// and loads fr_runtime32.dll / fr_runtime64.dll outside of loader lock.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <string>

namespace {

HMODULE g_real_version = nullptr;
HMODULE g_self_module = nullptr;
volatile LONG g_runtime_loaded = 0;

HMODULE get_real_version() {
    if (g_real_version) return g_real_version;
    wchar_t sys_dir[MAX_PATH] = {};
    UINT n = GetSystemDirectoryW(sys_dir, MAX_PATH);
    if (n > 0) {
        std::wstring path(sys_dir, n);
        path += L"\\version.dll";
        g_real_version = LoadLibraryW(path.c_str());
    }
    return g_real_version;
}

FARPROC resolve_ver(const char* name) {
    HMODULE m = get_real_version();
    return m ? GetProcAddress(m, name) : nullptr;
}

DWORD WINAPI load_runtime_thread(LPVOID) {
    wchar_t buf[MAX_PATH * 4] = {};
    DWORD n = GetModuleFileNameW(g_self_module, buf, static_cast<DWORD>(sizeof(buf) / sizeof(buf[0])));
    std::wstring dir(buf, n);
    size_t pos = dir.find_last_of(L"\\/");
    dir = (pos == std::wstring::npos) ? L"." : dir.substr(0, pos);

#if defined(_WIN64)
    std::wstring rt = dir + L"\\fr_runtime64.dll";
#else
    std::wstring rt = dir + L"\\fr_runtime32.dll";
#endif
    LoadLibraryW(rt.c_str());
    return 0;
}

void trigger_runtime_load() {
    if (InterlockedCompareExchange(&g_runtime_loaded, 1, 0) == 0) {
        HANDLE h = CreateThread(nullptr, 0, load_runtime_thread, nullptr, 0, nullptr);
        if (h) CloseHandle(h);
    }
}

} // namespace

extern "C" {

BOOL WINAPI Proxy_GetFileVersionInfoA(LPCSTR a, DWORD b, DWORD c, LPVOID d) {
    using Fn = BOOL(WINAPI*)(LPCSTR, DWORD, DWORD, LPVOID);
    auto fn = reinterpret_cast<Fn>(resolve_ver("GetFileVersionInfoA"));
    return fn ? fn(a, b, c, d) : FALSE;
}

BOOL WINAPI Proxy_GetFileVersionInfoW(LPCWSTR a, DWORD b, DWORD c, LPVOID d) {
    using Fn = BOOL(WINAPI*)(LPCWSTR, DWORD, DWORD, LPVOID);
    auto fn = reinterpret_cast<Fn>(resolve_ver("GetFileVersionInfoW"));
    return fn ? fn(a, b, c, d) : FALSE;
}

DWORD WINAPI Proxy_GetFileVersionInfoSizeA(LPCSTR a, LPDWORD b) {
    using Fn = DWORD(WINAPI*)(LPCSTR, LPDWORD);
    auto fn = reinterpret_cast<Fn>(resolve_ver("GetFileVersionInfoSizeA"));
    return fn ? fn(a, b) : 0;
}

DWORD WINAPI Proxy_GetFileVersionInfoSizeW(LPCWSTR a, LPDWORD b) {
    using Fn = DWORD(WINAPI*)(LPCWSTR, LPDWORD);
    auto fn = reinterpret_cast<Fn>(resolve_ver("GetFileVersionInfoSizeW"));
    return fn ? fn(a, b) : 0;
}

BOOL WINAPI Proxy_GetFileVersionInfoExA(DWORD a, LPCSTR b, DWORD c, DWORD d, LPVOID e) {
    using Fn = BOOL(WINAPI*)(DWORD, LPCSTR, DWORD, DWORD, LPVOID);
    auto fn = reinterpret_cast<Fn>(resolve_ver("GetFileVersionInfoExA"));
    return fn ? fn(a, b, c, d, e) : FALSE;
}

BOOL WINAPI Proxy_GetFileVersionInfoExW(DWORD a, LPCWSTR b, DWORD c, DWORD d, LPVOID e) {
    using Fn = BOOL(WINAPI*)(DWORD, LPCWSTR, DWORD, DWORD, LPVOID);
    auto fn = reinterpret_cast<Fn>(resolve_ver("GetFileVersionInfoExW"));
    return fn ? fn(a, b, c, d, e) : FALSE;
}

DWORD WINAPI Proxy_GetFileVersionInfoSizeExA(DWORD a, LPCSTR b, LPDWORD c) {
    using Fn = DWORD(WINAPI*)(DWORD, LPCSTR, LPDWORD);
    auto fn = reinterpret_cast<Fn>(resolve_ver("GetFileVersionInfoSizeExA"));
    return fn ? fn(a, b, c) : 0;
}

DWORD WINAPI Proxy_GetFileVersionInfoSizeExW(DWORD a, LPCWSTR b, LPDWORD c) {
    using Fn = DWORD(WINAPI*)(DWORD, LPCWSTR, LPDWORD);
    auto fn = reinterpret_cast<Fn>(resolve_ver("GetFileVersionInfoSizeExW"));
    return fn ? fn(a, b, c) : 0;
}

int WINAPI Proxy_GetFileVersionInfoByHandle(int a, HANDLE b, LPVOID* c, DWORD* d) {
    using Fn = int(WINAPI*)(int, HANDLE, LPVOID*, DWORD*);
    auto fn = reinterpret_cast<Fn>(resolve_ver("GetFileVersionInfoByHandle"));
    return fn ? fn(a, b, c, d) : 0;
}

DWORD WINAPI Proxy_VerFindFileA(DWORD a, LPCSTR b, LPCSTR c, LPCSTR d, LPSTR e, PUINT f, LPSTR g, PUINT h) {
    using Fn = DWORD(WINAPI*)(DWORD, LPCSTR, LPCSTR, LPCSTR, LPSTR, PUINT, LPSTR, PUINT);
    auto fn = reinterpret_cast<Fn>(resolve_ver("VerFindFileA"));
    return fn ? fn(a, b, c, d, e, f, g, h) : 0;
}

DWORD WINAPI Proxy_VerFindFileW(DWORD a, LPCWSTR b, LPCWSTR c, LPCWSTR d, LPWSTR e, PUINT f, LPWSTR g, PUINT h) {
    using Fn = DWORD(WINAPI*)(DWORD, LPCWSTR, LPCWSTR, LPCWSTR, LPWSTR, PUINT, LPWSTR, PUINT);
    auto fn = reinterpret_cast<Fn>(resolve_ver("VerFindFileW"));
    return fn ? fn(a, b, c, d, e, f, g, h) : 0;
}

DWORD WINAPI Proxy_VerInstallFileA(DWORD a, LPCSTR b, LPCSTR c, LPCSTR d, LPCSTR e, LPCSTR f, LPSTR g, PUINT h) {
    using Fn = DWORD(WINAPI*)(DWORD, LPCSTR, LPCSTR, LPCSTR, LPCSTR, LPCSTR, LPSTR, PUINT);
    auto fn = reinterpret_cast<Fn>(resolve_ver("VerInstallFileA"));
    return fn ? fn(a, b, c, d, e, f, g, h) : 0;
}

DWORD WINAPI Proxy_VerInstallFileW(DWORD a, LPCWSTR b, LPCWSTR c, LPCWSTR d, LPCWSTR e, LPCWSTR f, LPWSTR g, PUINT h) {
    using Fn = DWORD(WINAPI*)(DWORD, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPWSTR, PUINT);
    auto fn = reinterpret_cast<Fn>(resolve_ver("VerInstallFileW"));
    return fn ? fn(a, b, c, d, e, f, g, h) : 0;
}

DWORD WINAPI Proxy_VerLanguageNameA(DWORD a, LPSTR b, DWORD c) {
    using Fn = DWORD(WINAPI*)(DWORD, LPSTR, DWORD);
    auto fn = reinterpret_cast<Fn>(resolve_ver("VerLanguageNameA"));
    return fn ? fn(a, b, c) : 0;
}

DWORD WINAPI Proxy_VerLanguageNameW(DWORD a, LPWSTR b, DWORD c) {
    using Fn = DWORD(WINAPI*)(DWORD, LPWSTR, DWORD);
    auto fn = reinterpret_cast<Fn>(resolve_ver("VerLanguageNameW"));
    return fn ? fn(a, b, c) : 0;
}

BOOL WINAPI Proxy_VerQueryValueA(LPCVOID a, LPCSTR b, LPVOID* c, PUINT d) {
    using Fn = BOOL(WINAPI*)(LPCVOID, LPCSTR, LPVOID*, PUINT);
    auto fn = reinterpret_cast<Fn>(resolve_ver("VerQueryValueA"));
    return fn ? fn(a, b, c, d) : FALSE;
}

BOOL WINAPI Proxy_VerQueryValueW(LPCVOID a, LPCWSTR b, LPVOID* c, PUINT d) {
    using Fn = BOOL(WINAPI*)(LPCVOID, LPCWSTR, LPVOID*, PUINT);
    auto fn = reinterpret_cast<Fn>(resolve_ver("VerQueryValueW"));
    return fn ? fn(a, b, c, d) : FALSE;
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self_module = hinst;
        DisableThreadLibraryCalls(hinst);
        trigger_runtime_load();
    }
    return TRUE;
}

} // extern "C"
