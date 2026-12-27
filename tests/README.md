# Registry hive regression tests

These tests load `VirtHook.dll` directly into a small test process. This simulates the important part of the proxy-DLL workflow: the DLL is already loaded before the application accesses the registry. The test deliberately does not use `VirtLauncher.exe`. The x86 and x64 builds access the same logical registry path in the same `.hiv`; the DLL keeps HKCU\\Software shared and separates the default HKLM\\Software views by architecture.

## Build

1. Build the main project from the repository root using `BUILD.bat`. This produces `build\VirtHook32.dll` and `build\VirtHook64.dll`.
2. Run `tests\BUILD_TESTS.bat` from a Visual Studio Developer Command Prompt. It creates x86 and x64 test executables under `tests\build`.

## Run

Run `tests\RUN_TESTS.bat` as a normal user to test APPKEY persistence in both architectures. The script checks:

- HKCU\Software and HKLM\Software virtual writes.
- Nested key creation.
- Persistence across separate process launches.
- No corresponding keys leaked into the real HKCU/HKLM registry views.

Run the same script from an elevated command prompt to additionally exercise explicit MOUNT mode. MOUNT requires the relevant backup/restore privileges; if those privileges are unavailable, the test should fail rather than silently switching modes.

The script uses a random test ID and temporary hive files. It writes with x86 and x64 first, then verifies both independently against the same hive. It also checks both real WOW64 registry views for leakage. It does not delete the hive files automatically, so failed runs can be inspected.

## Manual mode selection

The test executable sets these environment variables before loading the DLL:

- `VIRTHOOK_HIVE`: full path to the hive file.
- `VIRTHOOK_HIVE_MODE`: `appkey` or `mount`.
- It clears `VIRTLAUNCHER_REG` so the legacy Launcher-owned registry path cannot take precedence.

## Important

These tests cover the default architecture view (32-bit process versus 64-bit process). Explicit cross-view requests using `KEY_WOW64_32KEY` / `KEY_WOW64_64KEY` are not yet separately virtualized and need a dedicated follow-up test. These are runtime regression tests, not proof of successful execution on every Windows version. Record the Windows build, process elevation, architecture, and test output when reporting results.


The Windows CI also creates a temporary standard Windows user and runs the APPKEY suite under that non-administrator token. The elevated test suite separately exercises MOUNT when the runner has the required privileges.
