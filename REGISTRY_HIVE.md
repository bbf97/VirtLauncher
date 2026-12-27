# Persistent registry hive mode

This branch adds `--registry-hive <file.hiv>` to VirtLauncher.

## Scope

The persistent mode stores registry changes in one native Windows hive file:
- `HKCU\Software\...`
- `HKLM\Software\...`

HKCR's per-user backing path (`HKU\<SID>_Classes`) is redirected into the hive's `HKCU\Software\Classes` tree. HKCR's machine backing path (`HKLM\Software\Classes`) is redirected into the hive's `HKLM\Software\Classes` tree. Other registry roots and paths remain real.

The existing `--registry [HivePath]` option is retained for compatibility, but the hook's routing logic is now Software-only.

## Usage

Run from an elevated command prompt:

```bat
VirtLauncher64.exe --registry-hive "D:\Sandboxes\MyApp.hiv" --exec "C:\Path\MyApp.exe"
```

The file is created on first use. Changes are saved after the target process tree exits. Use the same `.hiv` file with either the 32-bit or 64-bit launcher; do not run both against the same file concurrently.

## Lifecycle and recovery

- The launcher enables `SeRestorePrivilege` and `SeBackupPrivilege`.
- The hive is mounted under `HKU\<current-SID>\VirtLauncher_<path-hash>`.
- A named mutex serializes use of the same hive path across 32-bit and 64-bit launchers.
- A Job Object tracks descendants. The launcher does not save/unload until the Job Object becomes signaled.
- The Job Object uses `JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`, so a launcher crash closes the job and terminates remaining job members rather than leaving them using an orphaned hive.
- Saves are written to `.vl_tmp`; a `.vl_tmp.ready` marker allows recovery if the process is interrupted after a complete snapshot was produced.

## Important limitations

- Administrator elevation is required for native `RegLoadKeyW`, `RegSaveKeyW`, and `RegUnLoadKeyW` operations.
- Applications that cannot be assigned to the launcher's Job Object are rejected in persistent mode. Nested Job support depends on Windows version and the host process's existing Job constraints.
- Applications that deliberately use external brokers/services or launch work outside the inherited Job Object may access registry after the launcher believes the tree has ended. This is not a general-purpose OS sandbox.
- A forced system shutdown or power loss can still lose writes that were not flushed to a completed snapshot.
- The hive contains separate 32-bit and 64-bit registry views as Windows exposes them; applications may see different WOW64 views.
- This feature does not virtualize files. Use the existing filesystem option separately if needed.

## Smoke test

`tests\registry_hive_smoke.bat` checks HKCU/HKLM Software write/read persistence across 32-bit and 64-bit launcher invocations, and verifies the test keys were not written into the real registry. Run it elevated with both launcher builds and their matching hook DLLs present.
