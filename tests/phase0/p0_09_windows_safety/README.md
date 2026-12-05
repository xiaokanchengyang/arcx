# P0-09 & P0-11 Windows Safety, NTFS & DLL Validation Prototype

- **Entry Script:** [`../run_windows_checks.ps1`](../run_windows_checks.ps1)
- **Source:** [`src/main.c`](src/main.c), [`CMakeLists.txt`](CMakeLists.txt)
- **Tested Windows Environment:**
  - OS: `Microsoft Windows NT 10.0.26300.0` (Windows 11 x64, local NTFS `C:\ARCX-Windows-Test`, standard Medium Mandatory Level user session)
  - LLVM: `clang 23.1.4` (`Target: x86_64-pc-windows-msvc`), `clang++`, `clang-cl`, `lld-link`, `llvm-nm`, `llvm-readobj`
  - MSVC: `cl 19.52.37029` x64 (`MSVC 14.52.37025`), Visual Studio 18 CMake/Ninja + Windows 11 SDK
- **Saved Raw Logs:**
  - [`../reports/p0_09_windows_env_summary.log`](../reports/p0_09_windows_env_summary.log)
  - [`../reports/p0_09_windows_safety_clang.log`](../reports/p0_09_windows_safety_clang.log)
  - [`../reports/p0_09_windows_safety_msvc_cl.log`](../reports/p0_09_windows_safety_msvc_cl.log)
  - [`../reports/p0_11_windows_dll.log`](../reports/p0_11_windows_dll.log)

## Running on Windows

Copy `tests/phase0/` to a short local NTFS path (e.g. `C:\ARCX-Windows-Test`; **never** run directly on `\\wsl.localhost\` 9P/DrvFs) inside a standard Medium Mandatory Level Developer PowerShell for VS (note: sandboxed Low Mandatory Level tokens `S-1-16-4096` are blocked by Windows MIC from issuing `FSCTL_SET_REPARSE_POINT`):

```powershell
cd C:\ARCX-Windows-Test
powershell -ExecutionPolicy Bypass -File .\run_windows_checks.ps1
```
