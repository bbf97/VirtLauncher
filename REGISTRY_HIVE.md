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
├── __VirtHookView32
│   ├── HKEY_CURRENT_USER
│   │   └── Software
│   └── HKEY_LOCAL_MACHINE
│       └── Software
└── __VirtHookView64
    ├── HKEY_CURRENT_USER
    │   └── Software
    └── HKEY_LOCAL_MACHINE
        └── Software
```

## Modes

`VIRTHOOK_HIVE_MODE` accepts:

- `auto` (default): if the process is elevated, try MOUNT first; if the required privileges or mount operation are unavailable, fall back to APPKEY.
- `appkey`: use `RegLoadAppKeyW`. This is the normal non-administrator mode and also works for administrators. The hive is private and all operations are relative to the root handle returned by Windows.
- `mount`: use `RegLoadKeyW` under a dedicated `HKU\<SID>\VirtHook_<hash>` key. This requires `SeRestorePrivilege` and `SeBackupPrivilege`; the token must actually have those privileges.

APPKEY does not require mounting a hive under HKU/HKLM and does not require the special restore/backup privileges. MOUNT is useful when a real HKU namespace mount is specifically needed. APPKEY is the fallback when an elevated process cannot mount.

## Hive file path

By default the DLL uses the target executable's directory with the executable extension changed to `.hiv` when that directory is writable. If it is not writable (for example, under Program Files), it falls back to `%LOCALAPPDATA%\VirtHook\<program>_<path-hash>.hiv`.

Set `VIRTHOOK_HIVE` to override the path. Set `VIRTHOOK_HIVE_MODE` to `auto`, `appkey`, or `mount`.

## Saving and lifecycle

The DLL loads the hive lazily on the first in-scope registry operation, outside `DllMain` and the loader lock. On orderly `ExitProcess` or an in-process `NtTerminateProcess` targeting itself, it closes its tracked virtual registry handles, calls `RegFlushKey`, then closes the root handle. APPKEY is automatically unloaded by Windows when all handles to the hive are closed. MOUNT is explicitly unloaded when no other handles keep it busy.

`RegFlushKey` is intentionally not called on every registry write: Microsoft documents that it is expensive and blocks modifications to the hive while flushing. Unexpected forced termination (for example, an external `TerminateProcess`) cannot run the DLL's orderly-exit hook; Windows still owns the hive backing file, but the last unflushed changes are not guaranteed.

## 32-bit and 64-bit

Build both `VirtHook32.dll` and `VirtHook64.dll`. Each must match the target process architecture. The DLL keeps the default 32-bit and 64-bit process views in separate internal branches (`__VirtHookView32` and `__VirtHookView64`) inside the same `.hiv`, because an application hive is not mounted under the normal `HKLM\\Software` / `HKCU\\Software` namespace where WOW64 redirection normally applies. This preserves the normal separation between a 32-bit process and a 64-bit process using the same logical key path. Explicit cross-view opens that pass `KEY_WOW64_32KEY` or `KEY_WOW64_64KEY` are not yet routed to the alternate internal branch. APPKEY supports a shared hive file across processes; MOUNT is intended for one active process at a time because Windows will not mount the same hive file twice. Validate exact behavior on the Windows versions you support.

## Important

This feature virtualizes registry access only. It does not virtualize files. No launcher-side injection or launcher-owned hive session is required for the proxy-DLL workflow.

The current implementation has not yet been built or runtime-tested on Windows. Treat this document as the intended behavior until the x86/x64 build and persistence tests pass.
