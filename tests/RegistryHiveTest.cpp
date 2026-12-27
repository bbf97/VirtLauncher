#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string>
#include <iostream>

static bool CheckWin32(LONG rc, const wchar_t* operation)
{
    if (rc == ERROR_SUCCESS) return true;
    std::wcerr << operation << L" failed: " << rc << L"\n";
    return false;
}

static bool CheckTree(HKEY root, const std::wstring& path,
                      const wchar_t* valueName, const wchar_t* expected,
                      bool writeMode)
{
    HKEY key = NULL;
    LONG rc = ERROR_SUCCESS;
    if (writeMode) {
        DWORD disposition = 0;
        rc = RegCreateKeyExW(root, path.c_str(), 0, NULL,
            REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS, NULL, &key, &disposition);
    } else {
        rc = RegOpenKeyExW(root, path.c_str(), 0, KEY_READ, &key);
    }
    if (!CheckWin32(rc, writeMode ? L"RegCreateKeyExW" : L"RegOpenKeyExW"))
        return false;

    bool ok = true;
    if (writeMode) {
        DWORD bytes = (DWORD)((wcslen(expected) + 1) * sizeof(wchar_t));
        rc = RegSetValueExW(key, valueName, 0, REG_SZ,
            reinterpret_cast<const BYTE*>(expected), bytes);
        ok = CheckWin32(rc, L"RegSetValueExW");
    } else {
        wchar_t actual[256] = {};
        DWORD type = 0;
        DWORD bytes = sizeof(actual);
        rc = RegQueryValueExW(key, valueName, NULL, &type,
            reinterpret_cast<BYTE*>(actual), &bytes);
        ok = CheckWin32(rc, L"RegQueryValueExW");
        if (ok && (type != REG_SZ || wcscmp(actual, expected) != 0)) {
            std::wcerr << L"Unexpected registry data for " << path
                       << L": [" << actual << L"]\n";
            ok = false;
        }
    }

    RegCloseKey(key);
    return ok;
}

int wmain(int argc, wchar_t** argv)
{
    if (argc != 5) {
        std::wcerr << L"Usage: RegistryHiveTest.exe <VirtHook.dll> <hive.hiv> "
                      L"<appkey|mount|auto> <write|verify> <test-id>\n";
        return 2;
    }

    const std::wstring dllPath = argv[1];
    const std::wstring hivePath = argv[2];
    const std::wstring hiveMode = argv[3];
    const std::wstring action = argv[4];
    const std::wstring testId = (argc >= 6) ? argv[5] : L"";
    if (testId.empty()) {
        std::wcerr << L"Missing test-id.\n";
        return 2;
    }

    if (SetEnvironmentVariableW(L"VIRTHOOK_HIVE", hivePath.c_str()) == 0 ||
        SetEnvironmentVariableW(L"VIRTHOOK_HIVE_MODE", hiveMode.c_str()) == 0 ||
        SetEnvironmentVariableW(L"VIRTLAUNCHER_REG", NULL) == 0) {
        // Clearing an absent variable can return FALSE with ERROR_ENVVAR_NOT_FOUND.
        if (GetLastError() != ERROR_ENVVAR_NOT_FOUND) {
            std::wcerr << L"Unable to configure test environment: "
                       << GetLastError() << L"\n";
            return 3;
        }
    }

    HMODULE hook = LoadLibraryW(dllPath.c_str());
    if (!hook) {
        std::wcerr << L"LoadLibraryW failed: " << GetLastError()
                   << L" (" << dllPath << L")\n";
        return 4;
    }

    const bool writeMode = (action == L"write");
    if (!writeMode && action != L"verify") {
        std::wcerr << L"Action must be write or verify.\n";
        return 2;
    }

#ifdef _WIN64
    const wchar_t* arch = L"x64";
#else
    const wchar_t* arch = L"x86";
#endif
    const std::wstring suffix = L"VirtHookRegression\\" + testId +
                                L"\\" + arch + L"\\Deep\\Nested";
    const std::wstring hkcuPath = L"Software\\" + suffix;
    const std::wstring hklmPath = L"Software\\" + suffix;

    const wchar_t* marker = writeMode ? L"persisted-from-" : L"persisted-from-";
    const std::wstring expected = std::wstring(marker) + arch + L"-" + testId;
    const bool userOk = CheckTree(HKEY_CURRENT_USER, hkcuPath,
                                  L"Marker", expected.c_str(), writeMode);
    const bool machineOk = CheckTree(HKEY_LOCAL_MACHINE, hklmPath,
                                     L"Marker", expected.c_str(), writeMode);

    if (!userOk || !machineOk) {
        std::wcerr << L"REGISTRY_HIVE_TEST_FAILED mode=" << hiveMode
                   << L" action=" << action << L" arch=" << arch << L"\n";
        return 5;
    }

    std::wcout << L"REGISTRY_HIVE_TEST_OK mode=" << hiveMode
               << L" action=" << action << L" arch=" << arch
               << L" hive=" << hivePath << L"\n";

    // Do not FreeLibrary: orderly process exit must exercise the DLL's
    // ExitProcess flush path, just as it does for a proxy-loaded target.
    return 0;
}
