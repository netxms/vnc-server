# NetXMS VNC Server

NetXMS VNC Server is a VNC server for Windows 8 or later (x64). It runs as a Windows service. Connect with an RFB-compatible VNC viewer. The default RFB port is TCP 5900.

It is an opinionated fork of [UltraVNC](https://github.com/ultravnc/UltraVNC) 1.8.3.5, made for remote access from NetXMS. Features that NetXMS does not use and dead code are removed. The defaults are safe for our use.

Report issues at [github.com/netxms/vnc-server](https://github.com/netxms/vnc-server/issues).

## Differences from UltraVNC

- **Server only.** The viewer, the repeater, the single-click server (SC) and the HTTP server with noVNC are removed.
- **Smaller attack surface.** MS-Logon, the DSM encryption plugin loader, SchannelTLS, the UDP echo listener, text chat, file uploads and downloads, portable mode, the single-click prompt, outgoing (reverse) connections and repeater ID connections are removed.
- **One screen capture path.** The server captures with in-process DXGI Desktop Duplication and uses GDI polling as the fallback. The mirror drivers, the hooks, the external `ddengine64.dll` and the virtual display are removed.
- **Blank screen.** The server can blank the screen when a viewer connects. The blank screen can show a logo and text in any script, including right-to-left text.
- **Separate settings app.** An elevated app edits the settings. The service worker that runs as SYSTEM has no settings window. The app applies new settings without stopping the service.
- **Safe defaults.** A clean install listens on port 5900 on the loopback interface only.
- **MinGW build.** The server builds with MinGW-w64 only, on Windows or as a cross-build on macOS. The dependencies are linked statically.

## Install

Windows 8 and 8.1 require the Universal C Runtime update (KB2999226). If the runtime is missing, Setup stops. Install the update and run Setup again.

Setup installs the `nxvnc` service and the settings app in `%ProgramFiles%\NetXMS\VNC Server` and adds a Start menu shortcut for the app. Close the settings app in all Windows sessions before upgrading. Setup configures Windows to restart the service after a crash, on both new installs and upgrades. Windows waits 5 seconds after each of the first two failures and 30 seconds after each subsequent failure. The failure count resets after a day without a failure.

For unattended installation, run the setup executable with `/VERYSILENT /SUPPRESSMSGBOXES`. Use `/setpasswd=<password>` to supply a full-access password of 1–8 printable ASCII characters. A password cannot start with a hyphen, contain a double quote, or end with a backslash. With `/setpasswd` omitted or empty, a clean install has no password. Existing passwords and passwords in a bundled INI are kept.

Setup copies the bundled settings before running `nxvnc.exe -setpasswd` when a password is supplied. It then runs `nxvnc.exe -softwarecad`, configures the firewall, and runs `nxvnc.exe -install`. If writing the requested password fails, setup returns a nonzero exit code and skips service installation and startup. On an upgrade, the existing service stays disabled after a failed password write.

## Configuration

Open **NetXMS VNC Server Settings** from the Start menu and approve the User Account Control (UAC) prompt. Standard users need administrator credentials. The app edits `%ProgramData%\NetXMS\VNC Server\nxvnc.ini` for the `nxvnc` service. The server uses this file by default. The worker uses the first `-config "<file>"` argument. The `nxvnc` service supplies the ProgramData INI first.

- **OK** writes the INI and closes the dialog. **Apply** writes the INI and keeps the dialog open.
- With **Restart the service** checked (the default), OK and Apply also ask the running service to replace its worker. This disconnects all viewers. If the service is stopped, the app starts it unless it is disabled.
- Without it, current connections stay open. A saved change takes effect when the worker process starts next, for example after a service restart or a session switch. Changing users within the same session keeps the existing worker and its settings.
- **Cancel** discards unsaved edits, including password changes.

For a running service, OK closes the dialog when the service accepts the request. The new worker may still be starting. If the restart fails, the settings remain saved and the dialog stays open. Choose **OK** again to retry without making another edit. After a successful restart with **Apply**, OK does not restart the service again unless you edit a setting.

### Defaults

These `[admin]` values apply to a clean install and to any keys missing from an existing INI.

| Default | INI keys |
|---|---|
| Listen on loopback only | `LoopbackOnly=1` |
| Allow passwordless connections when no password is configured | `AuthRequired=0` |
| Use TCP port 5900 | `AutoPortSelect=0`, `PortNumber=5900` |
| Request a five-minute idle-input timeout from compatible viewers | `IdleInputTimeout=300` |

### Blank screen

When a full-control viewer connects, the server blanks the screen and blocks local keyboard and mouse input until that viewer disconnects or re-enables local input (`BlankOnConnect=1` in `[admin]`). This takes effect only with `BlankMonitorEnabled=1`. With `BlankInputsOnly=1` it blocks local input and does not blank the screen. Set `BlankOnConnect=0` to keep the screen visible. A viewer can still blank it with its toolbar button.

The **Blank screen** tab of the settings app sets these options and what the blank screen shows. The tab saves the text to the UTF-8 file named by `BlankTextFile`, or to `blank.txt` in the INI folder when it is not set. In the INI, the `[admin]` keys are these. A relative path is relative to the INI folder.

| Key | Value |
|---|---|
| `BlankLogo` | Image shown in the middle of each monitor: PNG, JPEG, BMP, GIF, TIFF, ICO, or another format that Windows can decode |
| `BlankTextFile` | UTF-8 text file shown under the logo. Each line takes its direction from its first strong letter. |
| `BlankText` | Text in the system code page, used when `BlankTextFile` is not set. `\n` starts a new line. |
| `BlankBackground` | Background color as `RRGGBB`. The default is `FFFFFF`. |
| `BlankTextColor` | Text color as `RRGGBB`. The default is `1F2A5C`. |
| `BlankFont` | Font name. The default is Segoe UI. |
| `BlankFontSize` | Text height in pixels. The default is 6% of the monitor height. |

To ship a logo and text with the installer, see [installer bundle](installer/bundle/README.md).

## Build and test

Build from the repository root with GNU Make and MinGW-w64. Other compilers are not supported. On macOS, install the cross-compiler and build tools with `brew install mingw-w64 cmake nasm`. On Windows, install the build tools from an MSYS2 UCRT64 shell.

```sh
pacman -S make git mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-nasm
```

- `make` downloads and builds the static dependencies and produces `nxvnc.exe` and `nxvnc-settings.exe` in `build/mingw64/`.
- `make test` builds and runs the capture geometry, host rule and file transfer refusal tests with the build host's C++17 compiler.
- `make clipboard-test` builds `tests/clipboard.exe`. Run it on Windows to check the extended clipboard wire format.

### Build the installer

On Windows, run `make installer` from the MSYS2 UCRT64 shell with Inno Setup 6 installed. It writes `nxvnc-<version>-x64-setup.exe` to `installer/setupfile/`. Set `ISCC` if the compiler is installed at a custom path. The default signing command is `C:\signtool\signtool.cmd`. Use `make installer SIGNTOOL=` to build an unsigned installer.

Optional site files go in `installer/bundle/`. Use `make installer BUNDLE='C:\path with spaces\site'` to use a different [bundle folder](installer/bundle/README.md).

## License

NetXMS VNC Server is distributed under the GNU General Public License, version 3 or later, the same as UltraVNC. [License](LICENSE)

NetXMS VNC Server is based on the work of the UltraVNC team and the projects that UltraVNC is based on.
