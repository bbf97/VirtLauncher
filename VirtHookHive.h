// VirtHook-owned persistent registry hive manager.
// Supports private application hives (non-admin) and HKU-mounted hives (admin).
#ifndef VIRTHOOK_HIVE_MANAGER_H
#define VIRTHOOK_HIVE_MANAGER_H

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#include <windows.h>
#include <sddl.h>
#include <string>
#include <wchar.h>
#include <stdio.h>
#include <wctype.h>

class VirtHookHiveManager {
public:
    enum Mode {
        MODE_NONE = 0,
        MODE_APPKEY,
        MODE_MOUNT
    };

    VirtHookHiveManager()
        : root_(NULL), mode_(MODE_NONE), mountedByThisProcess_(false),
          lastError_(ERROR_SUCCESS) {}

    static wchar_t* TracePathBuffer() {
        static wchar_t path[MAX_PATH * 4] = {};
        return path;
    }

    static void SetTracePath(const wchar_t* path) {
        wchar_t* destination = TracePathBuffer();
        destination[0] = L'\0';
        if (!path) return;
        size_t count = wcslen(path);
        const size_t capacity = MAX_PATH * 4;
        if (count >= capacity) count = capacity - 1;
        CopyMemory(destination, path, count * sizeof(WCHAR));
        destination[count] = L'\0';
    }

    static void Trace(const wchar_t* message) {
        const wchar_t* path = TracePathBuffer();
        if (!path[0]) return;

        HANDLE file = CreateFileW(path, GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (file == INVALID_HANDLE_VALUE) return;

        SetFilePointer(file, 0, NULL, FILE_END);
        char line[2048] = {};
        int bytes = WideCharToMultiByte(CP_UTF8, 0,
            message ? message : L"(null)", -1, line,
            (int)sizeof(line) - 2, NULL, NULL);
        if (bytes > 0) {
            --bytes;
            line[bytes++] = '\r';
            line[bytes++] = '\n';
            DWORD written = 0;
            WriteFile(file, line, (DWORD)bytes, &written, NULL);
            FlushFileBuffers(file);
        }
        CloseHandle(file);
    }

    DWORD LastError() const { return lastError_; }
    Mode GetMode() const { return mode_; }
    HKEY GetRoot() const { return root_; }
    bool IsReady() const { return root_ != NULL && mode_ != MODE_NONE; }
    bool IsAppKey() const { return mode_ == MODE_APPKEY; }
    bool IsMounted() const { return mode_ == MODE_MOUNT; }
    const std::wstring& GetHivePath() const { return hivePath_; }
    const std::wstring& GetMountSubKey() const { return mountSubKey_; }

    std::wstring GetNtBase() const {
        if (mode_ == MODE_MOUNT)
            return L"\\Registry\\User\\" + mountSubKey_;
        if (mode_ == MODE_APPKEY)
            return L"\\Registry\\VirtHookAppHive";
        return L"";
    }

    // requestedMode: "auto", "appkey", or "mount".
    // Auto uses MOUNT for an elevated administrator when its required
    // privileges are available; otherwise it uses APPKEY.
    bool Initialize(const std::wstring& hivePath,
                    const std::wstring& userSid,
                    const std::wstring& requestedMode) {
        if (IsReady()) return true;
        if (hivePath.empty()) {
            lastError_ = ERROR_INVALID_PARAMETER;
            return false;
        }
        wchar_t fullPath[MAX_PATH * 4] = {};
        DWORD fullLength = GetFullPathNameW(hivePath.c_str(),
            (DWORD)(sizeof(fullPath) / sizeof(fullPath[0])), fullPath, NULL);
        hivePath_ = (fullLength > 0 &&
                     fullLength < sizeof(fullPath) / sizeof(fullPath[0]))
            ? std::wstring(fullPath, fullLength) : hivePath;
        if (hivePath_.empty()) {
            lastError_ = ERROR_INVALID_PARAMETER;
            return false;
        }

        std::wstring mode = requestedMode;
        for (size_t i = 0; i < mode.size(); ++i)
            mode[i] = (WCHAR)towlower(mode[i]);

        if (mode.empty() || mode == L"auto") {
            if (!userSid.empty() && IsElevated() && TryMount(userSid)) return true;
            return TryAppKey();
        }
        if (mode == L"appkey") return TryAppKey();
        if (mode == L"mount") {
            if (userSid.empty()) {
                lastError_ = ERROR_INVALID_PARAMETER;
                return false;
            }
            if (TryMount(userSid)) return true;
            return false;
        }

        lastError_ = ERROR_INVALID_PARAMETER;
        return false;
    }

    // Flush before normal process exit. RegFlushKey is intentionally not
    // called on every write because it blocks registry activity system-wide.
    bool Flush() {
        if (!root_) {
            lastError_ = ERROR_INVALID_HANDLE;
            return false;
        }
        LONG rc = RegFlushKey(root_);
        lastError_ = (DWORD)rc;
        return rc == ERROR_SUCCESS;
    }

    // Call only after the hook has closed its tracked virtual handles.
    // APPKEY unloads automatically when all hive handles are closed.
    // MOUNT is explicitly unloaded only when this instance mounted it.
    bool Shutdown(bool flushFirst) {
        if (!root_) return true;
        Trace(L"Shutdown: begin");

        DWORD flushError = ERROR_SUCCESS;
        if (flushFirst) {
            Trace(L"Shutdown: flushing hive");
            if (!Flush())
                flushError = lastError_;
            Trace(L"Shutdown: flush returned");
        }

        HKEY root = root_;
        Trace(L"Shutdown: closing root handle");
        LONG closeRc = RegCloseKey(root);
        Trace(L"Shutdown: root close returned");
        if (closeRc != ERROR_SUCCESS) {
            lastError_ = (DWORD)closeRc;
            return false;
        }
        root_ = NULL;

        // Always attempt to unload a MOUNT hive even if RegFlushKey failed.
        // RegUnLoadKey performs the hive unload/flush path itself; returning
        // early here would leave the mount stranded under HKU after exit.
        if (mode_ == MODE_MOUNT && mountedByThisProcess_) {
            Trace(L"Shutdown: unloading MOUNT hive");
            LONG unloadRc = RegUnLoadKeyW(HKEY_USERS, mountSubKey_.c_str());
            Trace(L"Shutdown: RegUnLoadKey returned");
            if (unloadRc != ERROR_SUCCESS) {
                lastError_ = (DWORD)unloadRc;
                // The hive remains mounted. Do not delete or replace its file.
                return false;
            }
        }

        mode_ = MODE_NONE;
        mountedByThisProcess_ = false;
        lastError_ = flushError;
        return flushError == ERROR_SUCCESS;
    }

    static std::wstring GetDefaultHivePath() {
        wchar_t exePath[MAX_PATH * 4] = {};
        DWORD n = GetModuleFileNameW(NULL, exePath,
            (DWORD)(sizeof(exePath) / sizeof(exePath[0])));
        if (!n || n >= sizeof(exePath) / sizeof(exePath[0])) return L"";

        std::wstring exe(exePath, n);
        size_t slash = exe.find_last_of(L"\\/");
        std::wstring fileName = (slash == std::wstring::npos)
            ? exe : exe.substr(slash + 1);
        size_t fileDot = fileName.find_last_of(L'.');
        if (fileDot != std::wstring::npos)
            fileName.resize(fileDot);
        fileName += L".hiv";

        // Prefer a sidecar hive beside the executable when that directory is
        // writable (portable applications). Standard users often cannot write
        // under Program Files, so fall back to a per-user LocalAppData folder.
        std::wstring exeDir = (slash == std::wstring::npos)
            ? L"." : exe.substr(0, slash + 1);
        wchar_t probe[MAX_PATH] = {};
        if (GetTempFileNameW(exeDir.c_str(), L"vhk", 0, probe)) {
            DeleteFileW(probe);
            return exeDir + fileName;
        }

        wchar_t localAppData[MAX_PATH * 4] = {};
        DWORD localLen = GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData,
            (DWORD)(sizeof(localAppData) / sizeof(localAppData[0])));
        if (localLen && localLen < sizeof(localAppData) / sizeof(localAppData[0])) {
            std::wstring userDir = std::wstring(localAppData, localLen) + L"\\VirtHook";
            BOOL dirCreated = CreateDirectoryW(userDir.c_str(), NULL);
            DWORD dirError = dirCreated ? ERROR_SUCCESS : GetLastError();
            if (dirCreated || dirError == ERROR_ALREADY_EXISTS) {
                Trace(L"TryMount: privileges enabled; preparing mount");
        wchar_t hashText[32] = {};
                _snwprintf(hashText, 31, L"%016I64X", HashPath(exe));
                hashText[31] = L'\0';
                std::wstring uniqueName = fileName;
                size_t ext = uniqueName.find_last_of(L'.');
                uniqueName.insert(ext == std::wstring::npos ? uniqueName.size() : ext,
                                  std::wstring(L"_") + hashText);
                return userDir + L"\\" + uniqueName;
            }
        }

        // Last resort: preserve the sidecar choice. Initialization will report
        // the concrete access/path error if neither location is writable.
        return exeDir + fileName;
    }

    static std::wstring GetCurrentUserSid() {
        HANDLE token = NULL;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
            return L"";
        DWORD needed = 0;
        GetTokenInformation(token, TokenUser, NULL, 0, &needed);
        if (!needed) {
            CloseHandle(token);
            return L"";
        }
        BYTE* buffer = new BYTE[needed];
        if (!GetTokenInformation(token, TokenUser, buffer, needed, &needed)) {
            delete[] buffer;
            CloseHandle(token);
            return L"";
        }
        CloseHandle(token);

        LPWSTR sidText = NULL;
        TOKEN_USER* user = reinterpret_cast<TOKEN_USER*>(buffer);
        std::wstring result;
        if (ConvertSidToStringSidW(user->User.Sid, &sidText) && sidText) {
            result = sidText;
            LocalFree(sidText);
        }
        delete[] buffer;
        return result;
    }

private:
    HKEY root_;
    Mode mode_;
    bool mountedByThisProcess_;
    DWORD lastError_;
    std::wstring hivePath_;
    std::wstring mountSubKey_;

    static bool IsElevated() {
        HANDLE token = NULL;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
            return false;
        TOKEN_ELEVATION elevation = {};
        DWORD returned = 0;
        BOOL ok = GetTokenInformation(token, TokenElevation,
                                      &elevation, sizeof(elevation), &returned);
        CloseHandle(token);
        return ok && elevation.TokenIsElevated != 0;
    }

    static unsigned __int64 HashPath(const std::wstring& path) {
        unsigned __int64 hash = 1469598103934665603ULL;
        for (size_t i = 0; i < path.size(); ++i) {
            WCHAR ch = (WCHAR)towlower(path[i]);
            hash ^= (unsigned __int64)ch;
            hash *= 1099511628211ULL;
        }
        return hash;
    }

    bool EnablePrivilege(const wchar_t* name) {
        Trace(L"EnablePrivilege: opening process token");
        HANDLE token = NULL;
        if (!OpenProcessToken(GetCurrentProcess(),
                              TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
            lastError_ = GetLastError();
            Trace(L"EnablePrivilege: OpenProcessToken failed");
            return false;
        }
        Trace(L"EnablePrivilege: process token opened");

        TOKEN_PRIVILEGES tp = {};
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;

        // Avoid LookupPrivilegeValueW here. It goes through LSA/RPC and can
        // stall when called from the registry interception path. These two
        // privilege LUIDs are fixed by Windows.
        if (_wcsicmp(name, L"SeBackupPrivilege") == 0) {
            tp.Privileges[0].Luid.LowPart = 17L; // SeBackupPrivilege
            tp.Privileges[0].Luid.HighPart = 0;
        } else if (_wcsicmp(name, L"SeRestorePrivilege") == 0) {
            tp.Privileges[0].Luid.LowPart = 18L; // SeRestorePrivilege
            tp.Privileges[0].Luid.HighPart = 0;
        } else {
            if (!LookupPrivilegeValueW(NULL, name, &tp.Privileges[0].Luid)) {
                lastError_ = GetLastError();
                CloseHandle(token);
                Trace(L"EnablePrivilege: LookupPrivilegeValueW failed");
                return false;
            }
        }

        Trace(L"EnablePrivilege: adjusting token privileges");
        SetLastError(ERROR_SUCCESS);
        BOOL ok = AdjustTokenPrivileges(token, FALSE, &tp, sizeof(tp), NULL, NULL);
        DWORD error = GetLastError();
        CloseHandle(token);
        Trace(L"EnablePrivilege: token adjustment returned");
        if (!ok || error == ERROR_NOT_ALL_ASSIGNED) {
            lastError_ = error ? error : ERROR_PRIVILEGE_NOT_HELD;
            return false;
        }
        return true;
    }

    bool TryAppKey() {
        Trace(L"TryAppKey: enter");
        HKEY root = NULL;
        LONG rc = RegLoadAppKeyW(hivePath_.c_str(), &root,
                                 KEY_ALL_ACCESS, 0, 0);
        if (rc != ERROR_SUCCESS) {
            lastError_ = (DWORD)rc;
            return false;
        }
        root_ = root;
        mode_ = MODE_APPKEY;
        Trace(L"TryAppKey: RegLoadAppKey succeeded");
        mountedByThisProcess_ = false;
        lastError_ = ERROR_SUCCESS;
        return true;
    }

    bool TryMount(const std::wstring& userSid) {
        Trace(L"TryMount: enter");
        Trace(L"TryMount: enabling privileges");
        if (!EnablePrivilege(L"SeRestorePrivilege") ||
            !EnablePrivilege(L"SeBackupPrivilege"))
            return false;

        // RegLoadKey requires a valid hive file. Create a new empty hive
        // through APPKEY first when the caller supplied a new .hiv path.
        DWORD attributes = GetFileAttributesW(hivePath_.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            DWORD pathError = GetLastError();
            if (pathError != ERROR_FILE_NOT_FOUND &&
                pathError != ERROR_PATH_NOT_FOUND) {
                lastError_ = pathError;
                return false;
            }

            Trace(L"TryMount: creating initial hive with APPKEY");
            HKEY seedRoot = NULL;
            LONG seedRc = RegLoadAppKeyW(hivePath_.c_str(), &seedRoot,
                                         KEY_ALL_ACCESS, 0, 0);
            if (seedRc != ERROR_SUCCESS) {
                lastError_ = (DWORD)seedRc;
                return false;
            }
            Trace(L"TryMount: seed APPKEY loaded; flushing");
            LONG flushRc = RegFlushKey(seedRoot);
            Trace(L"TryMount: seed flushed; closing APPKEY root");
            LONG closeRc = RegCloseKey(seedRoot);
            Trace(L"TryMount: seed APPKEY root closed");
            if (flushRc != ERROR_SUCCESS) {
                lastError_ = (DWORD)flushRc;
                return false;
            }
            if (closeRc != ERROR_SUCCESS) {
                lastError_ = (DWORD)closeRc;
                return false;
            }
        }

        wchar_t hashText[32] = {};
        wchar_t userHashText[32] = {};
        _snwprintf(hashText, 31, L"%016I64X", HashPath(hivePath_));
        _snwprintf(userHashText, 31, L"%016I64X", HashPath(userSid));
        hashText[31] = L'\0';
        userHashText[31] = L'\0';

        // RegLoadKey's target is a direct child of HKEY_USERS. Keep the
        // current-user SID in the name hash rather than nesting the mount
        // below HKU\\<SID>.
        mountSubKey_ = std::wstring(L"VirtHook_") + hashText +
                       L"_" + userHashText;

        Trace(L"TryMount: calling RegLoadKeyW");
        LONG rc = RegLoadKeyW(HKEY_USERS, mountSubKey_.c_str(), hivePath_.c_str());
        if (rc != ERROR_SUCCESS) {
            wchar_t errorText[128] = {};
            _snwprintf(errorText, 127, L"TryMount: RegLoadKeyW failed rc=%lu",
                       (unsigned long)rc);
            Trace(errorText);
            lastError_ = (DWORD)rc;
            return false;
        }
        Trace(L"TryMount: RegLoadKeyW succeeded");

        Trace(L"TryMount: opening mounted hive root");
        HKEY root = NULL;
        rc = RegOpenKeyExW(HKEY_USERS, mountSubKey_.c_str(), 0,
                           KEY_ALL_ACCESS, &root);
        if (rc != ERROR_SUCCESS) {
            lastError_ = (DWORD)rc;
            RegUnLoadKeyW(HKEY_USERS, mountSubKey_.c_str());
            return false;
        }

        root_ = root;
        mode_ = MODE_MOUNT;
        Trace(L"TryMount: mount initialized");
        mountedByThisProcess_ = true;
        lastError_ = ERROR_SUCCESS;
        return true;
    }
};

#endif // VIRTHOOK_HIVE_MANAGER_H
