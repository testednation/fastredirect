// Synthetic Legacy Win32 Console Application
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

int main(int argc, char** argv) {
    int auto_exit_ms = 0;
    for (int i = 1; i < argc; ++i) {
        if (std::strncmp(argv[i], "--auto-exit-ms=", 15) == 0) {
            auto_exit_ms = std::atoi(argv[i] + 15);
        }
    }

    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    SetConsoleTextAttribute(hOut, FOREGROUND_GREEN | FOREGROUND_INTENSITY);
    std::printf("==================================================\n");
    std::printf("  LEGACY WIN32 CONSOLE APPLICATION (1998-2006)    \n");
    std::printf("==================================================\n");
    SetConsoleTextAttribute(hOut, FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE);
    std::printf("FastRedirect GPU Console Renderer Test Output:\n");
    for (int i = 1; i <= 6; ++i) {
        SetConsoleTextAttribute(hOut, static_cast<WORD>(9 + (i % 6)));
        std::printf("  [Line %d] DirectWrite / D3D9 GPU Console Stream OK\n", i);
    }
    SetConsoleTextAttribute(hOut, FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE);
    std::fflush(stdout);

    if (auto_exit_ms > 0) {
        Sleep(static_cast<DWORD>(auto_exit_ms));
    }
    return 0;
}
