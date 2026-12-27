#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string>
#include <iostream>
#include <cwchar>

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
    if (argc != 6) {
        std::wcerr << L"Usage: RegistryHiveTest.exe <VirtHook.dll> <hive.hiv> "
                      L"<appkey|mount|auto> <write|verify> <test-id>\n";
        return 2;
    }

    const std::wstring dllPath = argv[1];
    const std::wstring hivePath = argv[2];
    const std::wstring hiveMode = argv[3];
    const std::wstring action = argv[4];
    const std::wstring testId = argv[5];

    if (testId.empty()) {
        std::wcerr << L"Missing test-id.\n";
        return 2;
    }

    if (!SetEnvironmentVariableW(L"VIRTHOOK_HIVE", hivePath.c_str()) ||
        !SetEnvironmentVariableW(L"VIRTHOOK_HIVE_MODE", hiveMode.c_str())) {
        std::wcerr << L"Unable to configure test environment: "
                   << GetLastError() << L"\n";
        return 3;
    }
    // Remove the legacy Launcher override so the test exercises the
    // registry hive managed entirely by VirtHook.dll.
    SetEnvironmentVariableW(L"VIRTLAUNCHER_REG", NULL);

    wchar_t tracePath[1024] = {};
    DWORD traceLength = GetEnvironmentVariableW(L"VIRTHOOK_HIVE_TRACE",
        tracePath, (DWORD)(sizeof(tracePath) / sizeof(tracePath[0])));
    std::wcout << L"TEST_TRACE_PATH: "
               << (traceLength ? tracePath : L"(not set)") << std::endl;
    std::wcout << L"TEST_STAGE: before LoadLibrary" << std::endl;
    HMODULE hook = LoadLibraryW(dllPath.c_str());
    if (!hook) {
        std::wcerr << L"LoadLibraryW failed: " << GetLastError()
                   << L" (" << dllPath << L")\n";
        return 4;
    }

    std::wcout << L"TEST_STAGE: DLL loaded" << std::endl;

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
    // The logical key path is deliberately identical in x86 and x64.
    // The DLL must keep their default registry views separate internally.
    const std::wstring suffix = std::wstring(L"VirtHookRegression\\") +
        testId + L"\\Deep\\Nested";
    const std::wstring hkcuPath = std::wstring(L"Software\\") + suffix;
    const std::wstring hklmPath = std::wstring(L"Software\\") + suffix;
    // HKCU\\Software is shared by x86/x64 on current Windows.
    // HKLM\\Software has separate default WOW64 views.
    // The runner writes x86 first and x64 second, then verifies both.
    const wchar_t* userWriterArch = writeMode ? arch : L"x64";
    const std::wstring expectedUser = std::wstring(L"user-from-") +
        userWriterArch + L"-" + testId;
    const std::wstring expectedMachine = std::wstring(L"machine-from-") +
        arch + L"-" + testId;

    std::wcout << L"TEST_STAGE: before HKCU operation" << std::endl;
    const bool userOk = CheckTree(HKEY_CURRENT_USER, hkcuPath,
                                  L"Marker", expectedUser.c_str(), writeMode);
    std::wcout << L"TEST_STAGE: after HKCU operation; before HKLM operation" << std::endl;
    const bool machineOk = CheckTree(HKEY_LOCAL_MACHINE, hklmPath,
                                     L"Marker", expectedMachine.c_str(), writeMode);

    std::wcout << L"TEST_STAGE: after HKLM operation" << std::endl;
    if (!userOk || !machineOk) {
        std::wcerr << L"REGISTRY_HIVE_TEST_FAILED mode=" << hiveMode
                   << L" action=" << action << L" arch=" << arch << L"\n";
        return 5;
    }

    std::wcout << L"REGISTRY_HIVE_TEST_OK mode=" << hiveMode
               << L" action=" << action << L" arch=" << arch
               << L" hive=" << hivePath << L"\n";

    // Do not FreeLibrary: process termination must exercise the DLL's
    // orderly ExitProcess hive flush path.
    return 0;
}
