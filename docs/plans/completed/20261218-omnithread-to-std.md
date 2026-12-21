# Replace omnithread with std:: threading

## Overview

`omnithread/` is the server's threading layer (mutex, condition, semaphore, thread). The server already uses `std::mutex` in about 26 places, so two styles are mixed. omnithread also has bugs that affect the server today:

- `omni_condition::wait(DWORD)` (an UltraVNC addition) returns on timeout and leaves the waiter in the wait list. A second wait by the same thread while it is still the tail sets `cond_next` to itself. `signal()` then adds stale semaphore credits that wake later waits on any condition. `broadcast()` loops until the semaphore reaches its maximum value, and then it throws `omni_thread_fatal`, which nothing catches.
- Trigger: when the pixel format changes, the desktop thread holds the update lock and calls `vncServer::UpdateLocalFormat(true)`. That path goes through `DisableProtocol` → `EnableUpdates` → a 5 s `m_sync_sig` wait at lock depth 2. The wait cannot release the lock, so it times out. `EnableProtocol` waits again and makes the loop. The next `m_sync_sig->broadcast()` in the update thread turns forever under the update lock.
- `omni_thread::start()` passes the enum value to `SetThreadPriority`, so every thread starts at ABOVE_NORMAL.

This plan moves the server to `std::` primitives, deletes `omnithread/`, fixes what a correct condition variable makes visible, and states Windows 8+ as the supported OS.

## Decisions

- **Full `std::` migration; `omnithread/` is deleted.** The user rejected keeping the `omni_*` names on a smaller native core, because `std::` is already used.
- **Recursive where re-entry exists, plain elsewhere.** `std::recursive_mutex`: the desktop update lock, the buffer cache lock and the server clients lock. `std::mutex`: the desktop-thread return lock, the blacklist lock, the notify-list lock and the server desktop lock. Each recursive mutex gets a one-line comment that says why. De-recursing the cache and clients locks was offered and rejected (scope).
- **Every condition-variable wait runs at lock depth 1.** `condition_variable_any` releases a recursive mutex only once. The only wait at depth 2 was `m_sync_sig`, and it is removed.
- **`m_sync_sig` is removed, and nothing replaces it.** Every `EnableUpdates` caller holds the update lock. The update thread evaluates its predicate and runs `SendPalette`/`SendUpdate` only under that lock, so it re-checks `m_enable` before it touches the encoder or the socket.
- **The 4 s idle timeout asks the desktop for an update (`TriggerUpdate`) and then re-checks the predicate.** The self-kick through `TriggerUpdateThread` is removed: it worked only through the stale semaphore credit. This change goes in with the CV swap (Task 3), not before it (see facts).
- **Threads start at normal priority** (user decision; the ABOVE_NORMAL start was a bug). The client input thread raises itself to HIGHEST with `SetThreadPriority(GetCurrentThread(), ...)`.
- **Thread lifetimes stay as today.** No base class. The desktop, listener and client-update threads are joined by their owner, who then deletes them. The client thread is detached and deletes itself after `run()`, as `omni_thread::exit` does today.
- **The timed message box is deleted, not converted.** `vncTimedMsgBox::Do` has no caller.
- **Thread creation failure is caught (`std::system_error`) and mapped to the failure return that exists at each start site.** Today the same failure terminates the process. A failed viewer connection must not stop the service. Verification is by code review only (user decision): the failure needs resource exhaustion, and forcing it by hand at each site costs more than it finds.
- **Lock debug ids (`omni_mutex_lock l(x, 82)`) disappear.** An earlier answer kept them for an omni-layer rebuild. The full migration rewrites every call site anyway, so that answer no longer applies.
- **`cl_connected` gets an initial value in this change** (user decision): `true` in the `vncClient` constructor. The late assignment in `vncClientThread::run` and the old workaround in `TriggerUpdateThread` (`cl_connected = TRUE` when there are several viewers) are removed. The workaround can re-arm a client that is being torn down and start a new update thread for it.
- **`UpdatePalette(bool lock)` loses its parameter** (in `vncServer` and `vncClient`), and `vncClient::UpdatePalette` loses its dead update-lock guard. That guard is scoped to the `if`, so it never covered the write, and every caller passes `false`. A real update lock there would add a clients→update edge. `vncServer::UpdatePalette` keeps its clients lock around the client-list walk.
- **Windows 8 or later.** README, installer (`MinVersion=6.2`) and the revmux profile say so. Windows 8/8.1 need the Universal C Runtime update KB2999226, because the build imports `api-ms-win-crt-*`. Setup checks for `{sys}\ucrtbase.dll` and stops with a message that names KB2999226 (user decision).
- **Ruled out:**
  - Keeping the omni API on a `CONDITION_VARIABLE` core (superseded by the full migration).
  - `std::condition_variable` with a plain `std::mutex` for the update lock: the update thread re-locks it while it holds it.
  - Locking `vncClient::UpdateCursorShape`: the caller holds the clients lock, so this adds a clients→update edge and makes deadlock #1 more likely. A missed wake there costs at most the 4 s timeout.
  - Restoring AutoReconnect when the client thread fails to start: rare, and the loss is small.
  - Re-selecting the first-run predicate after the first wake: that branch leaves out cursor and resize on purpose (no update before the viewer's first request).
  - The full lifecycle rework (owner stop paths, server lifetime across client threads, atomics): filed as issues instead.

## Non-obvious facts from discovery

- **Recursion paths:**
  - Update lock: the update loop holds it and re-locks it around the PalmVNC/NewFBSize sends and the clipboard block. The desktop thread holds it and reaches `DisableProtocol`.
  - Cache lock: `CheckBuffer` and `EnableCache` call `ClearCache`, which locks it again.
  - Clients lock: `vncServer::Authenticated` deletes the desktop on init failure. `~vncDesktop` → `SetBlockInputState` → `NotifyClients_InputStateChange` then locks it again.
- **`GetUpdateLock()` is the desktop's `m_update_lock`.** `vncClient` and `vncEncodeMgr` both return it, so all viewers share one update lock with the desktop thread.
- **Under omnithread, the timeout self-kick also cleans the wait list.** Its `signal()` unlinks the stale waiter. If the self-kick is removed while `omni_condition` is still in use, every quiet viewer gets the self-linked list after 4 s. So the idle-loop change must land together with the CV swap.
- **`vncClient::NotifyUpdate`** is called from the client thread without the update lock. It changes `m_update_tracker` and `m_incr_rgn` and triggers the update thread. Without the stale credit, that wake can be lost, and the first-run wait has no timeout.
- **Deferred replies after SetEncodings** (`SendServerStateUpdate`, `SendMonitorInfo`, `NotifyExtendedClipboardSupport`) send without the update lock. The removed `m_sync_sig` wait usually let the update thread finish its sends first. `SendKeepAlive` already locks inside.
- **Only `rfbSetPixelFormat` and `rfbSetEncodings` call `DisableProtocol`/`EnableProtocol` on the client thread** (file transfer is removed).
- **The desktop-side format change (`UpdateLocalFormat(true)`) is probably unreachable on Windows 8+.** `vncDesktop::Startup` requires a 32 bpp DIB, and Windows 8+ desktops are 32-bit only.
- **`m_incr_rgn.assign_union(clipregion)`** at the top of the update loop runs before the lock is taken.
- **`m_clientquitsig`** has two waiters with different predicates (`WaitUntilAuthEmpty`, `WaitUntilUnauthEmpty`), so `RemoveClient` must `notify_all`.
- **`join(&returnval)` return values are never used.** The update thread calls the inherited `omni_thread::yield()` at the end of each loop pass.
- **The client thread object owns its `vncClient`** (`~vncClientThread` deletes it unless `m_deleted`). `AddClient` deletes the client when `Init` fails, so a failed start must clear the wrapper's client link before the wrapper is deleted. `m_client` is protected, so the wrapper clears it itself in its own `Init`.
- **The client thread's `std::thread` must not be a member of the object it deletes**: destroying a joinable `std::thread` calls `std::terminate`. It is a local in `vncClientThread::Init` and is detached there.
- **`vncdesktop.h` and `vncclient.h` name `vncDesktopThread` and `vncClientThread` only in `friend` declarations**, and `vncsockconnect.h` does not name its worker at all. A member pointer of the concrete type needs a namespace-scope forward declaration (GCC 16.2 rejects friend-only, even with `-fpermissive`).
- **`vncSockConnect::Init` binds and listens before it starts the thread**, and `EnableConnections` retries `Init` on the same object. A failed start must close the socket.
- **The `nxvnc.exe` link rule depends only on the object list.** If `nt.o` leaves the list, the old executable stays up to date and still contains omnithread. The final check needs a clean build.
- **Toolchain:** GCC 16.2 with the posix thread model. A static link of `std::thread`, `recursive_mutex` and `condition_variable_any` imports no `libwinpthread` DLL (Codex probe). The current build imports nothing newer than Windows 8. `stdhdrs.h` already sets `_WIN32_WINNT` 0x0602, but its comments say Windows 7.

## Verification

There is no automated threading test: `make test` covers only capture geometry, host rules and the file transfer refusal on the build host. Each task is gated by:
- `make -j8 all` green;
- `make test` green;
- each changed `.cpp`, compiled again with `-Wall -Wextra -fsyntax-only` and without `-w`, shows no new warnings compared with the base.

The behaviour is checked on Windows after Task 5 (see Post-Completion).

## Tandem

| Task | Writer | Reviewer |
|---|---|---|
| 1 | codex | claude |
| 2 | claude | codex |
| 3 | claude | codex |
| 4 | claude | codex |
| 5 | codex | claude |

## Implementation Steps

### Task 1: State Windows 8+ support

Layers: docs, installer, build headers, review profile.

- [x] README says Windows 8 or later (x64), and says that Windows 8/8.1 need KB2999226 (Universal C Runtime)
- [x] `installer/nxvnc.iss` uses `MinVersion=6.2`. `InitializeSetup` stops with a message that names KB2999226 when `{sys}\ucrtbase.dll` is missing.
- [x] the `stdhdrs.h` comments say Windows 8 (the values do not change)
- [x] `.revmux/profile.md` says Windows 8+, and no longer excludes Windows 8/8.1 compatibility from reports
- [x] `make -j8 all` and `make test` green

### Task 2: Update-thread synchronization without m_sync_sig

Layers: server (`vncClientUpdateThread`, `vncClient`, `vncClientThread`). This task still uses the omnithread API, so these changes land before the type change, and bisect separates the two. The idle loop does not change in this task (see facts).

- [x] `m_sync_sig` and its broadcasts are removed. `EnableUpdates` sets `m_enable`, signals `m_signal` and returns without a wait.
- [x] `m_incr_rgn.assign_union(clipregion)` runs under the update lock
- [x] `NotifyUpdate` holds the update lock from its entry through the trigger
- [x] `SendServerStateUpdate`, `SendMonitorInfo` and `NotifyExtendedClipboardSupport` take the update lock inside
- [x] `cl_connected` is initialized `true` in the `vncClient` constructor. The late assignment in `vncClientThread::run` and the several-viewers workaround in `TriggerUpdateThread` are removed.
- [x] `vncClientUpdateThread::get_time_now` and the commented `timedwait` block are removed
- [x] build, test and warning gates green

### Task 3: Mutexes, condition variables and the idle loop to std::

Layers: server (desktop, buffer, server, client, encode manager, sockets, desktop thread). Mechanical, except where noted.

- [x] The three recursive locks are `std::recursive_mutex`, each with a comment that says why. The other four are `std::mutex`.
- [x] Every `omni_mutex_lock` is `std::lock_guard`, or `std::unique_lock` where the scope waits. `omni_mutex_conditional_lock` is gone. `GetUpdateLock()` returns `std::recursive_mutex&` everywhere.
- [x] `m_signal` and `m_clientquitsig` are `std::condition_variable_any` members, and `m_returnsig` is a `std::condition_variable` member with a predicate wait. None of them is heap-allocated. `RemoveClient` uses `notify_all` on the quit signal.
- [x] The idle loop (not first-run) is one predicate loop with `wait_for(4s)`. It returns when `cl_connected` is false before a wait and after it. A timed-out wait calls `TriggerUpdate()` while the desktop thread runs. The `TriggerUpdateThread()` self-kick is gone. The first-run branch uses an untimed wait.
- [x] `UpdatePalette` in `vncServer` and `vncClient` has no `lock` parameter. `vncClient::UpdatePalette` has no update-lock guard. `vncServer::UpdatePalette` keeps its clients lock.
- [x] The files that included `omnithread.h` only for locks include `<mutex>` / `<condition_variable>` instead. The thread classes still derive from `omni_thread`.
- [x] build, test and warning gates green

### Task 4: Threads to std::thread

Layers: server (desktop thread, listener, client thread, client-update thread).

- [x] The desktop, listener and client-update threads own a `std::thread` member that `Init` starts. The owners call `join()` and then delete. The owner pointers have the concrete types, with forward declarations at namespace scope, and the destructors are reachable by the owner. `~vncClientUpdateThread` still clears `m_client->m_updatethread`.
- [x] The client thread runs on a `std::thread` that is local to `vncClientThread::Init`, never stored in the object. Its function runs `run()` and then deletes the object. A separate try block catches construction failure, and `detach()` is outside it. `m_thread_ClientThread` has the concrete type.
- [x] `vnctimedmsgbox.cpp`/`.h`, its include in `vncserver.cpp` and its Makefile entry are gone
- [x] `run_undetached(void*)` / `run(void*)` become `void run()`. `yield()` becomes `std::this_thread::yield()`. The input thread sets its own priority to HIGHEST and logs a failure.
- [x] Creation failure at each site leaves a consistent state:
  - the desktop skips the return wait, deletes and resets its thread, and returns `ERROR_DESKTOP_NO_DESKTOPTHREAD`;
  - the listener deletes and resets its thread, closes its socket, and returns FALSE;
  - `TriggerUpdateThread` deletes and resets the update thread, and kills the client;
  - `vncClientThread::Init` clears its own `m_client` and returns FALSE; `vncClient::Init` deletes and resets the wrapper and returns FALSE (`AddClient` stays the only deleter of the client).
- [x] build, test and warning gates green

### Task 5: Remove omnithread

Layers: build, repo.

- [x] `omnithread/` is deleted. The Makefile has no `omnithread/nt.cpp` and no `-Iomnithread`.
- [x] `grep -rn 'omni_\|omnithread' winvnc rfb rdr common Makefile` finds nothing
- [x] after `make clean` and `make -j8 all`, `x86_64-w64-mingw32-objdump -p` of `nxvnc.exe` and `nxvnc-settings.exe` lists no `libwinpthread`, `libstdc++` or `libgcc` DLL
- [x] the `docs/backlog/commented-out-code.md` grep hint no longer names `omnithread`
- [x] build, test and warning gates green. This plan moves to `docs/plans/completed/`.

## Post-Completion

**Manual verification on Windows (one Windows 10/11 machine, one Windows 8.1 machine; Windows 8 / Server 2012 (6.2) is untested unless such a machine is available):**
1. One viewer, static screen for more than 30 s, then a change on screen: the change shows at once, and the update thread uses no CPU while idle (Process Explorer).
2. Viewer-side protocol changes while updates flow: change the colour level and the encoding in the viewer options several times. That sends SetPixelFormat and SetEncodings, so `DisableProtocol`/`EnableProtocol` runs. Updates resume at once, and the stream stays valid (no viewer disconnect or garbage).
3. A viewer that enables server state, keepalive, idle time, monitor info and extended clipboard (UltraVNC viewer): the connection does not break right after SetEncodings, and clipboard copy in both directions works while the screen changes.
4. Two viewers, then a resolution change: the resize goes out before the new frame, and there is no stall.
5. Connect and disconnect a viewer about 20 times. Then stop the service with a viewer still connected (`WaitUntilAuthEmpty`): no hang, no crash, and the process thread count goes back to its start value between connections.
6. Process Explorer → Threads: the capture, update and listener threads run at normal priority, and the client input thread at highest.
7. Windows 8.1 with `C:\Windows\System32\ucrtbase.dll` present (KB2999226 installed): Setup installs and starts the service. On a machine where that file is absent: Setup stops with the KB2999226 message.

**Not exercised:** thread-creation failure paths (code review only, user decision), and the desktop-side `UpdateLocalFormat(true)` path (no way to change the desktop pixel format on Windows 8+).

**Follow-up issues (filed, out of scope):** netxms/vnc-server#1 lock-order inversion, #2 listener socket double delete, #3 unsynchronized thread flags, #4 KillClient deletes an unauthenticated client in use, #5 early update thread outlives the client socket.
