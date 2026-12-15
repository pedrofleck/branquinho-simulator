#define WIN32_LEAN_AND_MEAN
#include <windows.h>

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nCmdShow)
{
    (void)hInstance;
    (void)hPrevInstance;
    (void)lpCmdLine;
    (void)nCmdShow;

    wchar_t exePath[MAX_PATH] = { 0 };
    DWORD len = GetModuleFileNameW(NULL, exePath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH)
        return 1;

    for (DWORD i = len; i > 0; --i)
    {
        if (exePath[i - 1] == L'\\' || exePath[i - 1] == L'/')
        {
            exePath[i - 1] = L'\0';
            break;
        }
    }

    wchar_t workDir[MAX_PATH] = { 0 };
    wchar_t targetExe[MAX_PATH] = { 0 };
    lstrcpynW(workDir, exePath, MAX_PATH);
    lstrcpynW(targetExe, exePath, MAX_PATH);

    const wchar_t* relDir = L"\\bin\\Release";
    const wchar_t* relExe = L"\\bin\\Release\\main.exe";
    if (lstrlenW(workDir) + lstrlenW(relDir) >= MAX_PATH ||
        lstrlenW(targetExe) + lstrlenW(relExe) >= MAX_PATH)
        return 1;

    lstrcatW(workDir, relDir);
    lstrcatW(targetExe, relExe);

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    ZeroMemory(&pi, sizeof(pi));
    si.cb = sizeof(si);

    if (!CreateProcessW(targetExe, NULL, NULL, NULL, FALSE, 0, NULL, workDir, &si, &pi))
    {
        MessageBoxW(NULL, L"Nao foi possivel iniciar bin\\Release\\main.exe.", L"Branquinho", MB_ICONERROR | MB_OK);
        return 1;
    }

    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 0;
}
