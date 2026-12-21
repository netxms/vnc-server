# NetXMS VNC Server — review profile

## What this is
- This UltraVNC fork ships `nxvnc.exe` (the `nxvnc` Windows service and its RFB worker) and
  `nxvnc-settings.exe` (the elevated settings app). The installer calls `nxvnc.exe` with `-setpasswd`
  and `-softwarecad` and receives an exit code. No viewer, no repeater, no HTTP/noVNC, no MS-Logon, no DSM plugins.
- Windows 8 or later (x64). Windows 8 and 8.1 require the Universal C Runtime (KB2999226).
  The only build is the mingw-w64 GNU Make build (`make`), cross-compiled from
  macOS or built in MSYS2 UCRT64. MSVC, CMake and other upstream build systems were deleted.
- Screen capture: in-process DXGI Desktop Duplication (`DxgiSource`), with GDI polling (`GdiSource`) as the
  fallback. Both are `CaptureSource`s on the desktop thread. No mirror driver, hooks DLL or virtual display.
- Installer: `installer/nxvnc.iss` (Inno Setup, `make installer` on Windows), with optional site files in `installer/bundle/`.
- `make test` runs the capture geometry, host rule and file transfer refusal tests in C++17 on the build host.
  `make clipboard-test` builds a manual Windows test. Most behaviour needs a Windows smoke test.

## What a real failure looks like
- A viewer gets access without the configured authentication, or a password/hash leaks to a log or the wire.
- A crash, hang or deadlock in the server or service (lock order between `m_clientsLock`, the desktop update
  lock and the clipboard path; threads stopped while they hold a lock).
- Wrong pixels sent to viewers: missed damage, stale regions, cursor drawn into or left in the framebuffer,
  wrong geometry after a monitor switch, resolution change or DXGI/GDI switch.
- Malformed or hostile RFB input from a viewer that reads or writes out of bounds.
- Local input blocking that does not turn on or off when requested.
- An ini key that is read in one place and written with a different name or type in another.
- `make`, `make test` or the installer broken by the change.

## Blast radius
- Runs as SYSTEM on customer Windows hosts and accepts network connections. Security and stability defects
  are high severity.
- Ini compatibility with older UltraVNC or older fork versions is not a goal. Do not report removed or
  renamed settings as upgrade breaks.

## Reporting bar
- Report defects with a concrete trigger: a viewer action, a desktop event, a config value or a race.
- Report README/doc drift only when it would mislead someone who builds, installs or configures the server.
- Do not report: MSVC or 32-bit build problems, compatibility with Windows before 8, generic C++ modernisation
  of upstream code that the change does not touch, missing defensive checks for states no caller reaches.
- Bugs in old upstream code next to the change are pre-existing: say so, and do not mix them with defects the
  change adds. Known ones are in `docs/backlog/`.

## Deliberate conventions (not defects)
- Runtime names are `nxvnc`: `%ProgramData%\NetXMS\VNC Server\nxvnc.ini`, the `nxvnc` service, `Global\nxvnc_*`
  IPC names, `nxvnc.*` window messages. Source files, dirs, classes and resource IDs keep their upstream names
  (`winvnc/`, `UltraVNCService.*`, `IDI_WINVNC`) so upstream fixes can be cherry-picked.
- Viewer-protocol names stay: `!UVNCDIR-`, `!UVNCPFT-`, the Ultra encodings and `rfbUltraVNC*` constants.
- `-sc_exit`/`-sc_prompt` stay without SC_20. The session list stays for now.
- One commit for each change directly on `main`. Plans in `docs/plans/completed/` are never edited.
- Comments only where something is unexpected; missing comments are not a finding.
