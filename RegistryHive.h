// Persistent native registry hive support for VirtLauncher.
// The launcher owns the mounted hive for the lifetime of the target process tree.
#ifndef VIRTLAUNCHER_REGISTRY_HIVE_H
#define VIRTLAUNCHER_REGISTRY_HIVE_H

#include <windows.h>
#include <sddl.h>
#include <string>
#include <wchar.h>
#include <wctype.h>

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

        wchar_t hashText[32] = {};
        _snwprintf(hashText, 31, L"%016I64X", HashPath(hivePath_));
        hashText[31] = L'\\0';
        mountSubKey_ = userSid + L"\\VirtLauncher_" + hashText;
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
        if (!RecoverPendingSnapshot()) return false;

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
        if (!MarkSnapshotReady()) return false;

        RegCloseKey(root_);
        root_ = NULL;

        rc = RegUnLoadKeyW(HKEY_USERS, mountSubKey_.c_str());
        if (rc != ERROR_SUCCESS) {
            lastError_ = (DWORD)rc;
            // Keep the .tmp file: the next run can recover it.
            return false;
        }
        mounted_ = false;

        if (!MoveFileExW(tempPath.c_str(), hivePath_.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            lastError_ = GetLastError();
            return false; // Preserve temp snapshot for next-run recovery.
        }

        DeleteFileW(ReadyPath().c_str());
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
        return hivePath_ + L".vl_tmp";
    }

    std::wstring ReadyPath() const {
        return MakeTempPath() + L".ready";
    }

    bool MarkSnapshotReady() {
        HANDLE h = CreateFileW(ReadyPath().c_str(), GENERIC_WRITE, 0, NULL,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_HIDDEN, NULL);
        if (h == INVALID_HANDLE_VALUE) {
            lastError_ = GetLastError();
            return false;
        }
        const char marker[] = "VirtLauncher hive snapshot ready";
        DWORD written = 0;
        BOOL ok = WriteFile(h, marker, sizeof(marker) - 1, &written, NULL);
        DWORD writeError = ok ? ERROR_SUCCESS : GetLastError();
        BOOL flushed = FlushFileBuffers(h);
        DWORD flushError = flushed ? ERROR_SUCCESS : GetLastError();
        CloseHandle(h);
        if (!ok || written != sizeof(marker) - 1) {
            lastError_ = writeError ? writeError : ERROR_WRITE_FAULT;
            return false;
        }
        if (!flushed) {
            lastError_ = flushError ? flushError : ERROR_WRITE_FAULT;
            return false;
        }
        return true;
    }

    bool RecoverPendingSnapshot() {
        if (GetFileAttributesW(ReadyPath().c_str()) == INVALID_FILE_ATTRIBUTES)
            return true;
        if (GetFileAttributesW(MakeTempPath().c_str()) == INVALID_FILE_ATTRIBUTES) {
            // A crash may occur after MoveFileEx committed the snapshot but
            // before the ready marker was removed. In that case the target
            // hive already contains the committed snapshot.
            if (GetFileAttributesW(hivePath_.c_str()) != INVALID_FILE_ATTRIBUTES) {
                DeleteFileW(ReadyPath().c_str());
                return true;
            }
            lastError_ = ERROR_FILE_NOT_FOUND;
            return false;
        }
        if (!MoveFileExW(MakeTempPath().c_str(), hivePath_.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            lastError_ = GetLastError();
            return false;
        }
        DeleteFileW(ReadyPath().c_str());
        return true;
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

    bool SaveKeyToTemp(HKEY key, std::wstring& tempPath) {
        tempPath = MakeTempPath();
        DeleteFileW(tempPath.c_str());
        LONG rc = RegFlushKey(key);
        if (rc == ERROR_SUCCESS)
            rc = RegSaveKeyW(key, tempPath.c_str(), NULL);
        if (rc != ERROR_SUCCESS) {
            lastError_ = (DWORD)rc;
            return false;
        }
        return true;
    }

    bool ReplaceHiveFile(const std::wstring& tempPath) {
        if (!MoveFileExW(tempPath.c_str(), hivePath_.c_str(),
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

        std::wstring tempPath;
        bool saved = SaveKeyToTemp(stale, tempPath);
        RegCloseKey(stale);
        if (!saved) return false;
        if (!MarkSnapshotReady()) {
            // Do not unload: without the ready marker the snapshot is not
            // guaranteed recoverable. Leave the hive mounted for a retry.
            return false;
        }

        rc = RegUnLoadKeyW(HKEY_USERS, mountSubKey_.c_str());
        if (rc != ERROR_SUCCESS) {
            lastError_ = (DWORD)rc;
            return false;
        }
        bool replaced = ReplaceHiveFile(tempPath);
        if (replaced) DeleteFileW(ReadyPath().c_str());
        return replaced;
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
        if (!MarkSnapshotReady()) {
            RegUnLoadKeyW(HKEY_USERS, mountSubKey_.c_str());
            return false;
        }

        rc = RegUnLoadKeyW(HKEY_USERS, mountSubKey_.c_str());
        if (rc != ERROR_SUCCESS) {
            lastError_ = (DWORD)rc;
            return false;
        }
        bool replaced = ReplaceHiveFile(tempPath);
        if (replaced) DeleteFileW(ReadyPath().c_str());
        return replaced;
    }
};

#endif // VIRTLAUNCHER_REGISTRY_HIVE_H
