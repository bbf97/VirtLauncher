# DLL-owned persistent registry hive

Registry virtualization is owned by `VirtHook.dll`. The target program loads the DLL as its proxy/side-loaded module; `VirtLauncher.exe` is not required to start the target or manage the hive.

## Scope

Only these registry trees are virtualized:

- `HKCU\Software\...`
- `HKLM\Software\...`

The per-user backing path for HKCR (`HKU\<SID>_Classes`) is mapped to the hive's `HKEY_CURRENT_USER\Software\Classes` tree. The machine backing path (`HKLM\Software\Classes`) is already covered by `HKLM\Software`. Other roots and paths remain real.

The hive layout is:

```
.hiv
├── __VirtHookShared
│   └── HKEY_CURRENT_USER
│       └── Software
├── __VirtHookView32
│   └── HKEY_LOCAL_MACHINE
│       └── Software
└── __VirtHookView64
    └── HKEY_LOCAL_MACHINE
        └── Software
```

## Modes

`VIRTHOOK_HIVE_MODE` accepts:

- `auto` (default): if the process is elevated, try MOUNT first; if the required privileges or mount operation are unavailable, fall back to APPKEY.
- `appkey`: use `RegLoadAppKeyW`. This is the normal non-administrator mode and also works for administrators. The hive is private and all operations are relative to the root handle returned by Windows.
- `mount`: use `RegLoadKeyW` under a dedicated `HKU\<SID>\VirtHook_<hash>` key. This requires `SeRestorePrivilege` and `SeBackupPrivilege`; the token must actually have those privileges.

APPKEY does not require mounting a hive under HKU/HKLM and does not require the special restore/backup privileges. MOUNT is useful when a real HKU namespace mount is specifically needed. APPKEY is the fallback when an elevated process cannot mount. If a new `.hiv` path is used with MOUNT, the DLL first creates a valid empty hive through `RegLoadAppKeyW`, closes it, and then mounts it with `RegLoadKeyW`.

## Hive file path

By default the DLL uses the target executable's directory with the executable extension changed to `.hiv` when that directory is writable. If it is not writable (for example, under Program Files), it falls back to `%LOCALAPPDATA%\VirtHook\<program>_<path-hash>.hiv`.

Set `VIRTHOOK_HIVE` to override the path. Set `VIRTHOOK_HIVE_MODE` to `auto`, `appkey`, or `mount`. Set `VIRTHOOK_HIVE_TRACE` to a writable log-file path to enable diagnostic tracing; leave it unset for normal operation.

## Saving and lifecycle

The DLL loads the hive lazily on the first in-scope registry operation, outside `DllMain` and the loader lock. On orderly `ExitProcess` or an in-process `NtTerminateProcess` targeting itself, it closes its tracked virtual registry handles, calls `RegFlushKey`, then closes the root handle. APPKEY is automatically unloaded by Windows when all handles to the hive are closed. MOUNT is explicitly unloaded when no other handles keep it busy.

In APPKEY mode, the `.hiv` file is the backing application hive itself; the DLL does not export a second hive and replace the file afterward. Windows' registry manager updates that backing hive, and the DLL requests a final flush before closing its root handle. In MOUNT mode, the DLL flushes and then calls `RegUnLoadKeyW` to unload the mounted hive back to its file.

`RegFlushKey` is intentionally not called on every registry write: Microsoft documents that it is expensive and blocks modifications to the hive while flushing. Unexpected forced termination (for example, an external `TerminateProcess`) cannot run the DLL's orderly-exit hook; Windows still owns the hive backing file, but the last unflushed changes are not guaranteed.

## 32-bit and 64-bit

Build both `VirtHook32.dll` and `VirtHook64.dll`. Each must match the target process architecture. The DLL stores `HKCU\\Software` in one shared internal branch (`__VirtHookShared`), while it stores the default `HKLM\\Software` view in architecture-specific branches (`__VirtHookView32` and `__VirtHookView64`). This follows the standard WOW64 behavior on Windows 7 and newer: `HKCU\\Software` is shared, while `HKLM\\Software` is redirected. The application hive itself is not mounted under the normal `HKLM` / `HKCU` namespace, so the DLL implements this separation explicitly. This is the default-view policy, not a complete implementation of every WOW64 exception: Windows has additional shared/redirected subkeys under `HKLM\\Software` and `HKCU\\Software\\Classes`, and this version does not yet reproduce every per-subkey exception. Explicit cross-view opens that pass `KEY_WOW64_32KEY` or `KEY_WOW64_64KEY` are also not yet routed to the alternate internal branch. APPKEY supports a shared hive file across processes; MOUNT is intended for one active process at a time because Windows will not mount the same hive file twice. Validate exact behavior on the Windows versions you support.

## Important

This feature virtualizes registry access only. It does not virtualize files. No launcher-side injection or launcher-owned hive session is required for the proxy-DLL workflow.

The current implementation has not yet been built or runtime-tested on Windows. Treat this document as the intended behavior until the x86/x64 build and persistence tests pass.
