// Persistent native registry hive support for VirtLauncher.
// The launcher owns the mounted hive for the lifetime of the target process tree.
#ifndef VIRTLAUNCHER_REGISTRY_HIVE_H
#define VIRTLAUNCHER_REGISTRY_HIVE_H

#include <windows.h>
#include <sddl.h>
#include <string>
#include <wchar.h>

class RegistryHiveSession {
public:
    RegistryHiveSession()
        : mutex_(NULL), root_(NULL), mounted_(false), lastError_(ERROR_SUCCESS) {}

    ~RegistryHiveSession() {
        if (root_) RegCloseKey(root_);
        if (mutex_) CloseHandle(mutex_);
    }

    DWORD LastError() const { return lastError_; }

    bool Start(const std::wstring& hivePath,
               const std::wstring& userSid) {
        hivePath_ = hivePath;
        if (hivePath_.empty() || userSid.empty()) {
            lastError_ = ERROR_INVALID_PARAMETER;
            return false;
        }

        mountSubKey_ = userSid + L"\\VirtLauncher_" + HashPath(hivePath_);
        if (!AcquirePathMutex()) return false;

        if (!EnablePrivilege(SE_RESTORE_NAME) ||
            !EnablePrivilege(SE_BACKUP_NAME)) {
            if (lastError_ == ERROR_SUCCESS)
                lastError_ = GetLastError();
            return false;
        }

        // If a previous launcher crashed, the named hive may still be mounted.
        // The path mutex guarantees that no other VirtLauncher instance using
        // this file is currently managing it. Save and unload that stale mount
        // before loading the file again.
        if (!RecoverStaleMount()) return false;

        DWORD attr = GetFileAttributesW(hivePath_.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES) {
            if (GetLastError() != ERROR_FILE_NOT_FOUND &&
                GetLastError() != ERROR_PATH_NOT_FOUND) {
                lastError_ = GetLastError();
                return false;
            }
            if (!CreateInitialHive()) return false;
        } else if (attr & FILE_ATTRIBUTE_DIRECTORY) {
            lastError_ = ERROR_DIRECTORY;
            return false;
        }

        LONG rc = RegLoadKeyW(HKEY_USERS, mountSubKey_.c_str(), hivePath_.c_str());
        if (rc != ERROR_SUCCESS) {
            lastError_ = (DWORD)rc;
            return false;
        }
        mounted_ = true;

        rc = RegOpenKeyExW(HKEY_USERS, mountSubKey_.c_str(), 0,
                           KEY_ALL_ACCESS, &root_);
        if (rc != ERROR_SUCCESS) {
            lastError_ = (DWORD)rc;
            RegUnLoadKeyW(HKEY_USERS, mountSubKey_.c_str());
            mounted_ = false;
            return false;
        }
        return true;
    }

    bool SaveAndUnload() {
        if (!mounted_ || !root_) {
            lastError_ = ERROR_INVALID_HANDLE;
            return false;
        }

        LONG rc = RegFlushKey(root_);
        if (rc != ERROR_SUCCESS) {
            lastError_ = (DWORD)rc;
            return false;
        }

        std::wstring tempPath = MakeTempPath();
        DeleteFileW(tempPath.c_str());
        rc = RegSaveKeyW(root_, tempPath.c_str(), NULL);
        if (rc != ERROR_SUCCESS) {
            lastError_ = (DWORD)rc;
            return false; // Keep the hive mounted; do not discard unsaved state.
        }

        RegCloseKey(root_);
        root_ = NULL;

        if (!MoveFileExW(tempPath.c_str(), hivePath_.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            lastError_ = GetLastError();
            // Keep the mounted hive so the next invocation can recover it.
            return false;
        }

        rc = RegUnLoadKeyW(HKEY_USERS, mountSubKey_.c_str());
        if (rc != ERROR_SUCCESS) {
            lastError_ = (DWORD)rc;
            return false; // The .hiv snapshot is already safely updated.
        }

        mounted_ = false;
        lastError_ = ERROR_SUCCESS;
        return true;
    }

    std::wstring GetNtBase() const {
        return L"\\Registry\\User\\" + mountSubKey_;
    }

private:
    HANDLE mutex_;
    HKEY root_;
    bool mounted_;
    DWORD lastError_;
    std::wstring hivePath_;
    std::wstring mountSubKey_;

    static unsigned __int64 HashPath(const std::wstring& path) {
        unsigned __int64 hash = 1469598103934665603ULL;
        for (size_t i = 0; i < path.size(); ++i) {
            WCHAR ch = (WCHAR)towlower(path[i]);
            hash ^= (unsigned __int64)ch;
            hash *= 1099511628211ULL;
        }
        return hash;
    }

    std::wstring MakeTempPath() const {
        wchar_t suffix[64] = {};
        _snwprintf(suffix, 63, L".vl_tmp_%u", GetCurrentProcessId());
        suffix[63] = L'\0';
        return hivePath_ + suffix;
    }

    bool AcquirePathMutex() {
        unsigned __int64 hash = HashPath(hivePath_);
        wchar_t name[96] = {};
        _snwprintf(name, 95, L"Global\\VirtLauncherHive_%016I64X", hash);
        name[95] = L'\0';

        PSECURITY_DESCRIPTOR sd = NULL;
        SECURITY_ATTRIBUTES sa = {};
        sa.nLength = sizeof(sa);
        if (ConvertStringSecurityDescriptorToSecurityDescriptorW(
                L"D:(A;;GA;;;AU)", SDDL_REVISION_1, &sd, NULL)) {
            sa.lpSecurityDescriptor = sd;
        }

        mutex_ = CreateMutexW(sd ? &sa : NULL, FALSE, name);
        DWORD createError = GetLastError();
        if (sd) LocalFree(sd);
        if (!mutex_) {
            lastError_ = createError;
            return false;
        }

        DWORD wait = WaitForSingleObject(mutex_, INFINITE);
        if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
            lastError_ = GetLastError();
            return false;
        }
        return true;
    }

    bool EnablePrivilege(const wchar_t* privilegeName) {
        HANDLE token = NULL;
        if (!OpenProcessToken(GetCurrentProcess(),
                              TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
            lastError_ = GetLastError();
            return false;
        }

        TOKEN_PRIVILEGES tp = {};
        tp.PrivilegeCount = 1;
        if (!LookupPrivilegeValueW(NULL, privilegeName, &tp.Privileges[0].Luid)) {
            lastError_ = GetLastError();
            CloseHandle(token);
            return false;
        }
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
        SetLastError(ERROR_SUCCESS);
        BOOL ok = AdjustTokenPrivileges(token, FALSE, &tp, sizeof(tp), NULL, NULL);
        DWORD err = GetLastError();
        CloseHandle(token);
        if (!ok || err == ERROR_NOT_ALL_ASSIGNED) {
            lastError_ = err ? err : ERROR_PRIVILEGE_NOT_HELD;
            return false;
        }
        return true;
    }

    bool SaveKeyToPath(HKEY key, const std::wstring& destination) {
        std::wstring tempPath = MakeTempPath();
        DeleteFileW(tempPath.c_str());
        LONG rc = RegFlushKey(key);
        if (rc == ERROR_SUCCESS)
            rc = RegSaveKeyW(key, tempPath.c_str(), NULL);
        if (rc != ERROR_SUCCESS) {
            lastError_ = (DWORD)rc;
            return false;
        }
        if (!MoveFileExW(tempPath.c_str(), destination.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            lastError_ = GetLastError();
            return false;
        }
        return true;
    }

    bool RecoverStaleMount() {
        HKEY stale = NULL;
        LONG rc = RegOpenKeyExW(HKEY_USERS, mountSubKey_.c_str(), 0,
                                KEY_ALL_ACCESS, &stale);
        if (rc == ERROR_FILE_NOT_FOUND || rc == ERROR_PATH_NOT_FOUND)
            return true;
        if (rc != ERROR_SUCCESS) {
            lastError_ = (DWORD)rc;
            return false;
        }

        bool saved = SaveKeyToPath(stale, hivePath_);
        RegCloseKey(stale);
        if (!saved) return false;

        rc = RegUnLoadKeyW(HKEY_USERS, mountSubKey_.c_str());
        if (rc != ERROR_SUCCESS) {
            lastError_ = (DWORD)rc;
            return false;
        }
        return true;
    }

    bool CreateInitialHive() {
        HKEY empty = NULL;
        DWORD disposition = 0;
        LONG rc = RegCreateKeyExW(HKEY_USERS, mountSubKey_.c_str(), 0, NULL,
                                  REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS,
                                  NULL, &empty, &disposition);
        if (rc != ERROR_SUCCESS) {
            lastError_ = (DWORD)rc;
            return false;
        }

        std::wstring tempPath = MakeTempPath();
        DeleteFileW(tempPath.c_str());
        rc = RegSaveKeyW(empty, tempPath.c_str(), NULL);
        RegCloseKey(empty);
        if (rc != ERROR_SUCCESS) {
            lastError_ = (DWORD)rc;
            RegUnLoadKeyW(HKEY_USERS, mountSubKey_.c_str());
            return false;
        }

        rc = RegUnLoadKeyW(HKEY_USERS, mountSubKey_.c_str());
        if (rc != ERROR_SUCCESS) {
            lastError_ = (DWORD)rc;
            return false;
        }

        if (!MoveFileExW(tempPath.c_str(), hivePath_.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            lastError_ = GetLastError();
            return false;
        }
        return true;
    }
};

#endif // VIRTLAUNCHER_REGISTRY_HIVE_H
