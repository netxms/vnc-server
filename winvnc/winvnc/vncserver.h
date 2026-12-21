// This file is part of UltraVNC
// https://github.com/ultravnc/UltraVNC
// https://uvnc.com/
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// SPDX-FileCopyrightText: Copyright (C) 2002-2025 UltraVNC Team Members. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999-2002 Vdacc-VNC & eSVNC Projects. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 2000-2002 Const Kaplinsky. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 2002 RealVNC Ltd. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999 AT&T Laboratories Cambridge. All Rights Reserved.
//


// vncServer.h

// vncServer class handles the following functions:
// - Allowing clients to be dynamically added and removed
// - Propagating updates from the local vncDesktop object
//   to all the connected clients
// - Propagating mouse movements and keyboard events from
//   clients to the local vncDesktop
// It also creates the vncSockConnect
// servers, which respectively allow connections via sockets
// and via the ORB interface
extern bool			fShutdownOrdered;
class vncServer;

#if (!defined(_WINVNC_VNCSERVER))
#define _WINVNC_VNCSERVER

// Custom
#include "vncsockconnect.h"
#include "vncclient.h"
#include "rfbRegion.h"
#include "vncpasswd.h"

// Includes
#include "stdhdrs.h"
#include <mutex>
#include <condition_variable>
#include <list>
#include <thread>
#include <string>
#include <memory>

// adzm - 2010-07 - Extended clipboard
#include "common/Clipboard.h"

// Define a datatype to handle lists of windows we wish to notify
typedef std::list<HWND> vncNotifyList;

// Some important constants;
const int MAX_CLIENTS = 128;

// The vncServer class itself

class vncServer
{
public:

	friend class vncClientThread;
	HANDLE m_impersonationtoken;

	// Constructor/destructor
	vncServer();
	~vncServer();

	// Client handling functions
	virtual vncClientId AddClient(VSocket *socket);

	virtual BOOL Authenticated(vncClientId client);
	virtual void KillClient(vncClientId client);
	virtual void KillClient(LPSTR szClientName); // sf@2002
	bool AreThereMultipleViewers();

	virtual UINT AuthClientCount();
	virtual UINT UnauthClientCount();

	virtual void KillAuthClients();
	virtual void WaitUntilAuthEmpty();

	virtual void KillUnauthClients();
	virtual void WaitUntilUnauthEmpty();

	// Are any clients ready to send updates?
	virtual BOOL UpdateWanted();

	// Client info retrieval/setup
	virtual vncClient* GetClient(vncClientId clientid);
	virtual vncClientList ClientList();

	virtual const char* GetClientNameName(vncClientId client);

	// Let a client remove itself
	virtual void RemoveClient(vncClientId client);

	// Connect/disconnect notification
	virtual BOOL AddNotify(HWND hwnd);
	virtual BOOL RemNotify(HWND hwnd);

	virtual vncDesktop* GetDesktopPointer() {return m_desktop;}
	virtual void SetNewSWSize(long w,long h,BOOL desktop);
	virtual void SetBufferOffset(int x,int y);
	virtual void SetScreenOffset(int x,int y, bool single_display); //never locked
	virtual void InitialUpdate(bool value);
	short getOldestViewer();
	UINT getNumberViewers();

	virtual BOOL All_clients_initialalized();
	virtual BOOL AnyClientSupportsResize();
	void initialCapture_done();

	// Lock to protect the client list from concurrency - lock when reading/updating client list
	// Recursive: Authenticated can delete the desktop with the lock held, and
	// ~vncDesktop notifies the clients, which locks it again.
	std::recursive_mutex	m_clientsLock;
	std::mutex			m_clientsLockBlackList;
	std::mutex			m_clientsLock_notifyList;

	UINT				m_port;
	int					m_autocapt;

	virtual void ShutdownServer();

protected:
	// Send a notification message
	

public:
	virtual void DoNotify(UINT message, WPARAM wparam, LPARAM lparam);
	// Update handling, used by the screen server
	virtual rfb::UpdateTracker &GetUpdateTracker() {return m_update_tracker;};
	virtual void UpdateMouse();
	// adzm - 2010-07 - Extended clipboard
	//virtual void UpdateClipText(const char* text);
	virtual void UpdateClipTextEx(HWND hwndOwner, vncClient* excludeClient = NULL);
	virtual void UpdatePalette();
	virtual void UpdateLocalFormat(bool lock);

	void RefreshLocalInputBlock();

	// Client manipulation of the clipboard
	virtual void UpdateLocalClipText(LPSTR text);
	// adzm - 2010-07 - Extended clipboard
	virtual void UpdateLocalClipTextEx(ExtendedClipboardDataMessage& extendedClipboardDataMessage, vncClient* sourceClient);

	virtual void SetName(const char * name);
	virtual void SetPort(const UINT port_rfb);
	virtual void KillSockConnect();
	virtual void SetAutoPortSelect(const BOOL autoport);
	virtual void EnableRemoteInputs(BOOL enable);
	virtual void EnableJapInput(BOOL enable);
	virtual void ForceCursorShape(BOOL enable);
	virtual void EnableUnicodeInput(BOOL enable);

	// General connection handling

	// Socket connection handling
	virtual BOOL EnableConnections(BOOL on);
	void ApplyStartupSettings();
	virtual BOOL SockConnected();
	virtual BOOL SetLoopbackOnly(BOOL loopbackOnly);
	//virtual BOOL LoopbackOnly();

	BOOL SendExtraMouse();

	// Tray icon disposition
	virtual void SetNoScreensaver(BOOL NoScreensaver);

	virtual void GetScreenInfo(int &width, int &height, int &depth);

	// Handling of per-client connection authorisation
	virtual void SetAuthHosts(const char *hostlist);
	virtual char *AuthHosts();
	enum AcceptQueryReject {aqrAccept, aqrQuery, aqrReject};
	virtual AcceptQueryReject VerifyHost(const char *hostname);

	// Blacklisting of machines which fail connection attempts too often
	// Such machines will fail VerifyHost for a short period
	virtual void AddAuthHostsBlacklist(const char *machine);
	virtual void RemAuthHostsBlacklist(const char *machine);

	virtual UINT QueryAccept();
	virtual UINT QueryAcceptForSave();
	virtual UINT QueryAcceptLocked();

	// sf@2002 - Cursor handling
	virtual void EnableXRichCursor(BOOL fEnable);
	virtual BOOL IsXRichCursorEnabled() {return m_fXRichCursor;}; 

	// sf@2002
	virtual void DisableCacheForAllClients();
	virtual bool IsThereASlowClient();
	virtual bool IsThereAUltraEncodingClient();
	virtual bool IsThereAUltra2EncodingClient();
	virtual bool IsEncoderSet();


	virtual void Clear_Update_Tracker();
	virtual void UpdateCursorShape();


    void NotifyClients_InputStateChange();

	void TriggerUpdate();
	void SetHasMouse();

	bool OS_Shutdown;
	char* getInfoMsg();

protected:
	// The vncServer UpdateTracker class
	// Behaves like a standard UpdateTracker, but propagates update
	// information to active clients' trackers

	class ServerUpdateTracker : public rfb::UpdateTracker {
	public:
		ServerUpdateTracker() : m_server(0) {};

		virtual void init(vncServer *server) {m_server=server;};

		virtual void add_changed(const rfb::Region2D &region);
		virtual void add_cached(const rfb::Region2D &region);
		virtual void add_copied(const rfb::Region2D &dest, const rfb::Point &delta);
	protected:
		vncServer *m_server;
	};

	friend class ServerUpdateTracker;

	ServerUpdateTracker	m_update_tracker;

	// Internal stuffs
protected:
	// Connection servers
	vncSockConnect		*m_socketConn;


	// The desktop handler
	vncDesktop			*m_desktop;
	// Name of this desktop
	char				*m_name;

	// Blacklist structures
	struct BlacklistEntry {
		BlacklistEntry *_next;
		char *_machineName;
		LARGE_INTEGER _lastRefTime;
		UINT _failureCount;
		BOOL _blocked;
	};
	BlacklistEntry		*m_blacklist;
	bool				m_settingsApplied;
	
	// The client lists - list of clients being authorised and ones
	// already authorised
	vncClientList		m_unauthClients;
	vncClientList		m_authClients;
	vncClient			*m_clientmap[MAX_CLIENTS];
	vncClientId			m_nextid;

	std::mutex			m_desktopLock;
	// Signal set when a client removes itself
	std::condition_variable_any	m_clientquitsig;
	// Set of windows to send notifications to
	vncNotifyList		m_notifyList;

	// Modif sf@2002

	// Modif sf@2002 - v1.1.x

	// sf@2002 - Cursor handling
	BOOL m_fXRichCursor; 

	HINSTANCE   hWtsLib;

	DWORD startTime;
    BOOL m_fSendExtraMouse;
	bool KillAuthClientsBuzy;	
};

#endif
