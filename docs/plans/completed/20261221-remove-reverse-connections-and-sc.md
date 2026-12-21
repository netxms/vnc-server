# Remove outgoing connections and the single-click prompt

## Overview

nxvnc still carries two UltraVNC features that NetXMS does not use:

- **Outgoing (reverse) connections**: the `-connect`, `-autoreconnect`, `-id:`, `-stopreconnect` and `-repeater`
  switches, eight registered window messages that ask the worker to dial out, the outgoing connection dialog, the
  reconnect and repeater logic in `vncClient`/`vncServer`, the cloud thread, and the settings-app Network tab
  (`service_commandline`, `ReverseAuthRequired`).
- **Single-click (SC) leftovers**: `-sc_exit`, `-sc_prompt` and auth type `rfbUltraVNC_SCPrompt` (0x68) with
  `AuthSCPrompt()`.

NetXMS reaches the server through its agent on `localhost:5900`, so the server never needs to dial out. This plan
removes both features. Inbound connections, all UltraVNC encodings and messages, RDP mode and the accept dialog stay.

"Each task is green" means `make -j8 all` and `make test` pass after the task, and the warning pass (the compile
line of each changed file again with `-Wall -Wextra -fsyntax-only`, without `-w`) shows no new warnings.

## Decisions

- **UltraVNC Viewer keeps working** (user). All UltraVNC encodings (Ultra, Ultra2, XZ, Zstd variants, ZlibHex,
  CoRRE, cache) and messages (SetScale, SetSW, SetMonitor, GII) stay.
- **Keep auth type 17 (`rfbUltraVNC`) with its Continue round and the 0x75 marker** (Codex, verified). They are not
  SC. The UltraVNC viewer selects 17 first and then sets `new_ultra_server`; without it the viewer replaces Ultra2
  with ZRLE. 0x75 makes the viewer send the Unicode ClientInit name that the accept dialog and OSD show. The second
  auth round after 17 stays mandatory. Only 0x68, its state, offer, case, continuation and prompt go.
- **RDP mode, `clearconsole` and the misc UI settings stay** (user; not chosen for removal this round).
- **The service ignores `[admin] service_commandline`** (user). The worker command line becomes `-config`, optional
  `-preconnect`, then `-service_run` or `-service_rdp_run`. Filtering the value or deleting it at setup was ruled
  out. `-multi` through this key stops working; the service starts one worker anyway.
- **Old INI keys stay** in existing files. `save()` edits a copy and writes only keys it knows, so
  `service_commandline`, `ReverseAuthRequired`, `UseBridge`, `AllowInjection`, `cloudServer` and `cloudEnabled`
  stay untouched and unread. Deleting them would be a write the admin did not ask for. A writer goes no later than
  its UI, so no intermediate commit adds or rewrites a retired key.
- **`m_auth`/`m_shared` go** (from plan review). With the listener as the only client creator both are always
  FALSE. The `auth`/`shared` parameters go through the `AddClient` → `vncClient::Init` → `vncClientThread::Init`
  chain, and so do the `m_auth` auth bypasses in `FilterClients_Ask_Permission`, `FilterClients_Blacklist`,
  `AuthenticateClient` and `AuthenticateLegacyClient`. The `VerifyHost` calls and rejection handling in both
  filters stay. The share/priority checks keep their behaviour with
  `!m_shared` read as true. Keeping the fields set to FALSE was ruled out: it leaves dead bypasses in network code.
- **No new host tests.** The change is deletion only; `make test` covers capture geometry, host rules and the file
  transfer refusal, none of which change. A source grep (Task 3) and the Windows checks in Post-Completion cover the
  rest.
- **One commit for each task, directly on main.**

## Non-obvious facts from discovery

- **Upgrade trap that drives the task order.** The service puts `service_commandline` before the worker switch. A
  value such as `-autoreconnect ID:1234 -connect host` reaches a worker that no longer knows these switches: it shows
  the usage message box and exits, and the service never gets a working worker. Task 1 retires the reader before any
  switch goes, so no intermediate commit has this trap.
- **`ScExit`/`ScPrompt` are not INI keys.** Only `-sc_exit` and `-sc_prompt` set them, and `WinMain` resets both to
  false after `settings->Initialize`. `SettingsManager` has only defaults and accessors.
- **The connection-dialog cancel branch.** In `vncMenu::WndProc`, the three outgoing-dialog handlers close the
  worker when the dialog is cancelled and `getScPrompt()` holds. Task 2 removes the whole cancel-to-`ID_CLOSE`
  branch, not only the `getScPrompt()` term: without the term an ordinary cancel would close an idle worker until
  Task 3 removes the dialogs.
- **Last-client exit in `~vncClient`.** The condition becomes `RunningFromExternalServiceRdp() && !fShutdownOrdered`.
  Keep the inner null-server or both-counts-zero check and the process-specific `FindWinVNCWindow(true)` lookup with
  its `G_MENU_HWND` fallback. `vncServer::RemoveClient` already orders the RDP shutdown when the desktop exists; the
  destructor path covers a client that ends before the desktop is created. No SC branch stays.
- **Reposts in `vncClientThread::run`.** After a failed `InitVersion`, a failed `InitAuthenticate` and at the end of
  the session, `run` reposts an add-client message when auto-reconnect is on. These three blocks call
  `postHelper::PostAddNewClient4`/`PostAddNewClient`, so they go in Task 3 with the senders. The blacklist cleanup,
  `RemoveClient` calls and returns next to them stay. After Task 3 nothing can turn auto-reconnect on.
- **Repeater keepalive loop in `InitVersion`.** The outer loop resends the server version each time the peer sends
  12 bytes that start with `REP`, and the timeout is per receive. An inbound client can hold a pre-auth slot forever
  by sending `REP` every 29 seconds, past the 30-second handshake timeout. Task 4 removes the loop and the
  `TryReconnect` retry with its `Sleep`, so `InitVersion` is one send, one read and the `RFB` and major-version
  checks.
- **Window message filters.** Four filters (auto-reconnect, stop reconnect, stop all, repeater ID) are always on;
  the four add-client filters are on only with `AllowInjection`. `AllowInjection` controls nothing else, so it goes
  with them. `MSGFLT_ADD` is also used in `vncdesktopsink.cpp`; that stays.
- **Keep in the worker window**: timer 1's `updateUser` (it detects a service user change and ends the desktop
  thread; only its `ClientTimerReconnect` branch goes), timer 2 (RDP mode), `ID_CLOSE`/`ID_CLOSE_SILENT`,
  `DefWindowProc`, and `FindWinVNCWindow` (`-kill` uses the any-process mode). `-multi` stays.
- **Dead with the reverse path**: `SetProtocolVersion` and the `"0.0.0.0"` version sentinel (the incoming caller
  passes NULL), `TryReconnect`, the reconnect state copied between clients, the server retry worker with
  `vncServer::pThis` and `StopReconnectAll`, the repeater host/ID storage, the write-only `SetOutgoing`/`m_outgoing`,
  `Set/GetCapability` on server and client (the capability argument is always zero), `ListAuthClients`/
  `ListUnauthClients` (no callers), and `INCOMING_PORT_OFFSET` in both `rfb.h` copies.
  `NotifyClients_InputStateChange` sits among the retry functions and stays.
- **Keep the timeouts**: the 30-second handshake timeout, the idle timeout after auth and the negotiated RFB
  keepalive do not depend on reconnect; only the repeater timeout override goes.
- **Sockets.** `VSocket::Resolve4/6/Resolve` lose all callers. `CreateConnect`/`Connect` stay: the server uses them
  to test local ports and to wake the listener at shutdown.
- **iphlpapi.** The only import in `nxvnc.exe` is `GetAdaptersInfo` in the MAC-derived code next to `CloudThread`;
  `nxvnc-settings.exe` never imported it. `vsocket.h` includes `<iphlpapi.h>` for two unused EStats typedefs that
  need `PMIB_TCPROW` and `TCP_ESTATS_TYPE`; removing the include alone fails to compile. The include and both
  typedefs go together, then `-liphlpapi` from `SYSLIBS`. `MAX_HOST_NAME_LEN` is used only by `cloudServer`.
- **`IDC_CHECKBRIDGE`** has no control in `nxvnc-settings.rc` today; only the `GetDlgItem` guard and the
  `resource.h` ID remain.

## Implementation Steps

### Task 1: Service ignores `service_commandline`; settings app loses the Network tab

Service, settings app, `SettingsManager`.

- [x] `createWinvncExeCall` no longer reads `service_commandline`; `SERVICE_COMMANDLINE_SIZE` goes and
      `APP_PATH_SIZE` covers only the quoted exe, `-config "<ini>"` and the generated switches
- [x] Network page removed: `PageTemplates` entry, `IDD_FORM_Network`, the load/collect code for
      `IDC_SERVICE_COMMANDLINE`, `IDC_REVERSEAUTH`, `IDC_CHECKBRIDGE`, and their `resource.h` IDs
- [x] `SettingsManager` drops `service_commandline` and `UseBridge` (default, read, accessors, write), and the
      `ReverseAuthRequired` writer and setter. Its default, read and getter stay until Task 4 because the retry
      worker still reads it
- [x] green: `make -j8 all`, `make test`, warning pass

### Task 2: Remove the single-click prompt

Server handshake, command line, worker window, `SettingsManager`, README, backlog.

- [x] 0x68 removed from `rfbproto.h` (with its stale SC comment) and from `AuthenticateClient` (state, offer, case,
      continuation) with `AuthSCPrompt()` and the then-unused `getinfo` declaration in `vncclient.cpp`; type 17,
      Continue and 0x75 unchanged
- [x] `-sc_exit`/`-sc_prompt` removed from the parser and the usage text; `ScExit`/`ScPrompt` members, accessors
      and the two resets in `WinMain` removed
- [x] remaining users simplified: the `~vncClient` last-client exit, `PostToWinVNC`, and the three cancel branches
      in `vncMenu::WndProc` removed whole (see facts); the connection dialog's `getScPrompt` condition
- ➕ the pre-3.8 version-number comment in `rfbproto.h` (minor versions 14/16/18 for SC_PROMPT, file transfer)
      removed whole as the stale SC comment: the server always sends 3.8 and no code reads those versions
- [x] README "Smaller attack surface" lists the single-click prompt; `docs/backlog/dtwinver-for-one-string.md`
      no longer names `AuthSCPrompt` as a `getinfo()` user
- [x] green: `make -j8 all`, `make test`, warning pass

### Task 3: Remove the outgoing-connection entry points in the worker

Worker window, command line, client thread, `HelperFunctions`, resources, Makefile, `SettingsManager`.

- [x] the eight `postHelper` messages, their registrations, `ChangeWindowMessageFilter` calls and handlers removed;
      `AllowInjection` removed from `SettingsManager`; `NXVNC_WINDOW_MESSAGE` removed from `branding.h`; the
      posted-connection comment in `vncmenu.h` updated
- [x] `PostAddNewClient*`, `PostToWinVNC`, `PostToThisWinVNC` and the other senders removed with the three repost
      blocks in `vncClientThread::run` (see facts); `FindWinVNCWindow` and `G_MENU_HWND` stay
- [x] timer 1 keeps only `updateUser`
- [x] `-connect`, `-autoreconnect` (with `ID:`), `-id:`, `-stopreconnect`, `-repeater` removed with their globals,
      parser state and deferred replay; the usage text lists the remaining switches
- [x] `IDD_OUTGOING_CONN` removed: `vncconndialog.cpp/.h`, its include in `vncmenu.cpp`, the `SERVER_SRC` entry,
      the `winvnc.rc` template and layout data, the `Localization.h` strings and the `resource.h` IDs (with the
      unused cloud/bridge command IDs); `IDD_ACCEPT_CONN` stays
- [x] source check: `grep` over `winvnc/`, `common/` and `rfb/` finds none of the retired switches (anchored at
      start of line or after a non-word character, so the RDP picker text "pre-connect" does not match), the eight
      `RegisterWindowMessage` names or `MENU_*_MSG`
- ➕ the usage text keeps only `-install | -uninstall` and `-setpasswd`; the other switches are internal (service,
      helpers) or modifiers (`-multi`, `-config`) that do nothing alone
- [x] green: `make -j8 all`, `make test`, warning pass

### Task 4: Remove the reverse-connection core in `vncServer` and `vncClient`

Server client management, client handshake, sockets, `SettingsManager`, README.

- [x] `vncServer::AddClient` reduced to `AddClient(VSocket*)`; the listener is the only caller; the `auth`/`shared`
      parameters, `m_auth`/`m_shared` and the `m_auth` bypasses go (see decisions)
- [x] `InitVersion` is one version exchange with validation: the `REP` loop, `TryReconnect` retry, `Sleep`,
      `SetProtocolVersion` and the version sentinel removed
- [x] removed: repeater/ID handling, reconnect state transfer, the server retry worker with `pThis`,
      `StopReconnectAll`, `SetOutgoing`, `Set/GetCapability`, `ListAuthClients`/`ListUnauthClients`,
      `VSocket::Resolve*`, `INCOMING_PORT_OFFSET`; the type-17 description in `rfbproto.h` no longer says it is
      unused
- [x] `ReverseAuthRequired` removed from `SettingsManager`
- [x] kept and unchanged: `VerifyHost`, accept dialog, password rules, both share/priority checks, loopback check,
      handshake/idle timeouts, RFB keepalive, `NotifyClients_InputStateChange`, `CreateConnect`/`Connect`
- [x] README "Smaller attack surface" lists outgoing (reverse) connections and repeater ID connections
- ➕ `AuthenticateLegacyClient` picks `rfbVncAuth` or `rfbNoAuth` from the password alone; its
      `rfbInvalidAuth` abort could no longer happen and went with the `m_auth` term
- [x] green: `make -j8 all`, `make test`, warning pass

### Task 5: Remove the cloud thread and iphlpapi

Server, sockets, `SettingsManager`, Makefile.

- [x] `CloudThread`, its members and the MAC-derived code removed; `cloudServer`/`cloudEnabled` and
      `MAX_HOST_NAME_LEN` removed from `SettingsManager`
- ➕ Only a forward declaration and an unused pointer remained of `CloudThread`. The server constructor still
      called `generateCode()` and copied its result into `code`, which had no readers. Both are gone.
- [x] `<iphlpapi.h>` and the two EStats typedefs removed from `vsocket.h`; `-liphlpapi` removed from `SYSLIBS`
- [x] `x86_64-w64-mingw32-objdump -p build/mingw64/nxvnc.exe` shows no `IPHLPAPI.DLL` import
- [x] green: `make -j8 all`, `make test`, warning pass
- [x] move this plan to `docs/plans/completed/`

⚠️ Branch review (revmux `comprehensive`, round 01-initial, 4/4 sources): no findings against the branch. Seven
pre-existing problems were reported and left for the user to file, none of them caused or widened by this branch
(Claude and Codex agreed): shutdown deletes pending clients under the accept dialog; disconnect-oldest blacklists
the incoming viewer; `ConnectPriority` is checked apart from `Authenticated()`; the listener keeps `new_socket`
after `AddClient`; RDP timer 2 ignores pending clients; `vncAcceptDialog` leaks; the Unicode ClientInit name can
exceed `infoMsg` in UTF-8.

## Post-Completion

Windows checks, with logging on:

1. UltraVNC Viewer, RFB 3.8, auto-detection off, 32-bit color: with a password, "Client selected auth type" logs
   17 then 2; with no password and `AuthRequired=0`, 17 then 1. A distinctive viewer name shows in the accept
   dialog or OSD (0x75 Unicode ClientInit). The viewer keeps Ultra2 (a ZRLE fallback means type 17 was lost).
2. Viewers that force RFB 3.3 and RFB 3.7 with None reach the first framebuffer update.
3. NetXMS desktop client and the web client (noVNC) connect.
4. Second viewer: a shared one is refused with `ConnectPriority=3` and coexists with priority 0; a non-shared one
   with priority 2 is refused and the first stays connected.
5. Old INI with `service_commandline=-autoreconnect ID:1 -connect host -sc_prompt`, `ReverseAuthRequired=0`,
   `UseBridge=1`, `AllowInjection=1`, `cloudServer=sentinel.invalid` and no `cloudEnabled` line: the worker's actual command line has none of the
   old value, no usage box shows, and a local viewer connects. Then make a real edit in the settings app with
   Restart the service checked and Apply: the new worker's command line is the same, a viewer connects, the five
   retired lines are unchanged and no `cloudEnabled` line appears. The service reports RUNNING before it starts
   the worker, so check the worker process and a connection, not the service state.
6. The settings app opens and saves; there is no Network tab.
7. `nxvnc.exe -connect host` shows the new usage text.
8. RDP mode with an active RDP session: the picker worker (`-preconnect -service_run`) starts, selecting a session
   starts `-service_rdp_run`, and after the last viewer disconnects the picker returns. On the selected worker,
   cancel its only pending connection before the desktop is created: the `ID_CLOSE` log line must come at once,
   not after the 30-second RDP timer.
9. A user change in the same session (timer 1 `updateUser`): the desktop thread restarts.
10. Raw TCP client (PowerShell `TcpClient` or `ncat`) to port 5900: sending `REP 000.000\n` closes the connection at
    once; sending nothing closes it after about 30 seconds.

## Tandem

| Task | Writer | Reviewer |
|------|--------|----------|
| 1 | codex | claude |
| 2 | claude | codex |
| 3 | claude | codex |
| 4 | claude | codex |
| 5 | codex | claude |

⚠️ The decision "one commit for each task, directly on main" is replaced for this run: the tasks land as one commit
each on the branch `remove-reverse-connections-and-sc`, and `finalize` brings them to main.
