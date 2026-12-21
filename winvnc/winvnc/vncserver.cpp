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


// vncServer.cpp

// vncServer class implementation

// Includes
#include "stdhdrs.h"
#include <string.h>
#include <lmcons.h>
#include "winvnc.h"
#include "vncserver.h"
#include "vncsockconnect.h"
#include "vncclient.h"
#include "mmsystem.h" // sf@2002
#include "SettingsManager.h"
#include "HostRules.h"
#include "Localization.h" // ACT : Add localization on messages


extern bool g_Desktop_running;
extern bool g_DesktopThread_running;
void* vncServer::pThis;

void vncServer::ServerUpdateTracker::add_changed(const rfb::Region2D& rgn) {
	vncClientList::iterator i;
	std::lock_guard l(m_server->m_clientsLock);
	for (i = m_server->m_authClients.begin(); i != m_server->m_authClients.end(); i++) {
		vncClient* client = m_server->GetClient(*i);
		std::lock_guard ll(client->GetUpdateLock());
		client->GetUpdateTracker().add_changed(rgn);
	}
}

void vncServer::ServerUpdateTracker::add_cached(const rfb::Region2D& rgn) {
	vncClientList::iterator i;
	std::lock_guard l(m_server->m_clientsLock);
	for (i = m_server->m_authClients.begin(); i != m_server->m_authClients.end(); i++) {
		vncClient* client = m_server->GetClient(*i);
		std::lock_guard ll(client->GetUpdateLock());
		client->GetUpdateTracker().add_cached(rgn);
	}
}

void
vncServer::ServerUpdateTracker::add_copied(const rfb::Region2D& dest, const rfb::Point& delta) {
	vncClientList::iterator i;
	std::lock_guard l(m_server->m_clientsLock);
	for (i = m_server->m_authClients.begin(); i != m_server->m_authClients.end(); i++) {
		vncClient* client = m_server->GetClient(*i);
		std::lock_guard ll(client->GetUpdateLock());
		client->GetUpdateTracker().add_copied(dest, delta);
	}
}

char* vncServer::generateCode() {
	PIP_ADAPTER_INFO AdapterInfo{};
	DWORD dwBufLen = sizeof(IP_ADAPTER_INFO);
	char* mac_addr = (char*)malloc(18);
	if (mac_addr == NULL)
		return NULL;
	mac_addr[0] = '\0';

	AdapterInfo = (IP_ADAPTER_INFO*)malloc(sizeof(IP_ADAPTER_INFO));
	if (AdapterInfo == NULL) {
		free(mac_addr);
		return NULL; // it is safe to call free(NULL)
	}

	// Make an initial call to GetAdaptersInfo to get the necessary size into the dwBufLen variable
	if (GetAdaptersInfo(AdapterInfo, &dwBufLen) == ERROR_BUFFER_OVERFLOW) {
		free(AdapterInfo);
		AdapterInfo = (IP_ADAPTER_INFO*)malloc(dwBufLen);
		if (AdapterInfo == NULL) {
			free(mac_addr);
			return NULL;
		}
	}

	if (GetAdaptersInfo(AdapterInfo, &dwBufLen) == NO_ERROR) {
		// Contains pointer to current adapter info
		PIP_ADAPTER_INFO pAdapterInfo = AdapterInfo;
		do {
			// technically should look at pAdapterInfo->AddressLength
			//   and not assume it is 6.
			sprintf_s(mac_addr, 18, "%02X%02X%02X%02X%02X",
				pAdapterInfo->Address[0],// pAdapterInfo->Address[1],
				pAdapterInfo->Address[4], pAdapterInfo->Address[3],
				pAdapterInfo->Address[2], pAdapterInfo->Address[5]);

			if (!(pAdapterInfo->Address[0] == 0 && pAdapterInfo->Address[4] == 0 &&
					pAdapterInfo->Address[3] == 0 && pAdapterInfo->Address[2] == 0 &&
					pAdapterInfo->Address[5] == 0)) {
				free(AdapterInfo);
				return mac_addr; // caller must free.
			}

			pAdapterInfo = pAdapterInfo->Next;
		} while (pAdapterInfo && pAdapterInfo->Address[0] == 0);
	}
	free(AdapterInfo);
	return mac_addr; // caller must free.
}



// Constructor/destructor
vncServer::vncServer()
{
	// used for our retry timer proc;
	pThis = this;
	AutoReconnect_counter = 0;
	// Initialise some important stuffs...
	m_socketConn = NULL;
	m_desktop = NULL;
	m_name = NULL;
	m_port = DISPLAY_TO_PORT(0);
	m_blacklist = 0;
	m_settingsApplied = false;
	// Clear the client mapping table
	for (int x = 0; x < MAX_CLIENTS; x++)
		m_clientmap[x] = NULL;
	m_nextid = 0;
	// Initialise the update tracker
	m_update_tracker.init(this);
	m_fXRichCursor = false;
	// sf@2003 - Autoreconnect
	m_fAutoReconnect = false;
	m_fIdReconnect = false;
	m_AutoReconnectPort = 0;
	strcpy_s(m_szAutoReconnectAdr, "");
	memset(m_szAutoReconnectId, 0, sizeof(m_szAutoReconnectId));
	m_impersonationtoken = NULL; //byteboon
	OS_Shutdown = false;
	startTime = GetTickCount();
	m_fSendExtraMouse = TRUE;
	retryThreadHandle = NULL;
	retrysock = NULL;
	char* generatedcode = generateCode();
	if (generatedcode != NULL) {
		strcpy_s(code, generatedcode);
		free(generatedcode);
	}

}

vncServer::~vncServer()
{
	
	ShutdownServer();}

void
vncServer::ShutdownServer()
{
	vnclog.Print(LL_STATE, VNCLOG("shutting down server object2\n"));
	m_fAutoReconnect = FALSE;
	m_fIdReconnect = FALSE;

	// If there is a socket_conn object then delete it
	if (m_socketConn != NULL) {
		delete m_socketConn;
		m_socketConn = NULL;
	}

	if (retrysock != NULL)
		retrysock->Shutdown();

	//if some reconnect is running wait until timeout
	if (retryThreadHandle != NULL) {
		WaitForSingleObject(retryThreadHandle, INFINITE);
		CloseHandle(retryThreadHandle);
		retryThreadHandle = NULL;
	}

	// Modif Jeremy C.
	if (m_impersonationtoken)
		CloseHandle(m_impersonationtoken);

	// Remove any active clients!
	KillAuthClients();
	KillUnauthClients();

	// Wait for all the clients to die
	WaitUntilAuthEmpty();
	WaitUntilUnauthEmpty();

	// Don't free the desktop until no KillClient is likely to free it
	{	std::lock_guard l(m_desktopLock);
	if (m_desktop != NULL) {
		delete m_desktop;
		m_desktop = NULL;
	}
	}
	while (g_Desktop_running)
	{
		Sleep(100);
		vnclog.Print(LL_STATE, VNCLOG("Waiting for desktop to shutdown\n"));
	}

	if (m_name != NULL)
	{
		free(m_name);
		m_name = NULL;
	}

	// Free the host blacklist
	std::lock_guard l(m_clientsLockBlackList);
	while (m_blacklist) {
		vncServer::BlacklistEntry* current = m_blacklist;
		m_blacklist = m_blacklist->_next;

		free(current->_machineName);
		delete current;
	}

}

// Client handling functions
vncClientId vncServer::AddClient(VSocket* socket, BOOL auth, BOOL shared, BOOL outgoing)
{
	return AddClient(socket, auth, shared, 0, NULL, outgoing);
}

vncClientId vncServer::AddClient(VSocket* socket, BOOL auth, BOOL shared, rfbProtocolVersionMsg* protocolMsg, BOOL outgoing)
{
	return AddClient(socket, auth, shared, 0, protocolMsg, outgoing);
}

// adzm 2009-07-05 - repeater IDs
vncClientId vncServer::AddClient(VSocket* socket, BOOL auth, BOOL shared, int capability, rfbProtocolVersionMsg* protocolMsg,
	BOOL outgoing)
{
	return AddClient(socket, auth, shared, 0, protocolMsg, NULL, NULL, 0, outgoing);
}

// adzm 2009-07-05 - repeater IDs
vncClientId vncServer::AddClient(VSocket* socket, BOOL auth, BOOL shared, int capability, rfbProtocolVersionMsg* protocolMsg,
	VString szRepeaterID, VString szHost, VCard port, BOOL outgoing)
{
	vnclog.Print(LL_STATE, VNCLOG("AddClient() started\n"));
	vncClient* client;
	std::lock_guard l(m_clientsLock);
	vncClientId clientid = m_nextid;
	do {
		clientid = (clientid + 1) % MAX_CLIENTS;
		if (clientid == m_nextid) {
			delete socket;
			return -1;
		}
	} while (m_clientmap[clientid] != NULL);

	// Create a new client and add it to the relevant client list
	client = new vncClient();
	if (client == NULL) {
		delete socket;
		return -1;
	}
	client->setTiming(GetTickCount());
	// Set the client's settings
	client->SetOutgoing(outgoing);
	client->SetProtocolVersion(protocolMsg);
	client->SetCapability(capability);
	client->EnableKeyboard(settings->getEnableRemoteInputs());
	client->EnablePointer(settings->getEnableRemoteInputs());
	client->EnableGii(settings->getEnableRemoteInputs());
	client->EnableJap(settings->getEnableJapInput() ? true : false);
	client->ForceCursorShape(settings->getForceCursorShape() ? true : false);
	client->EnableUnicode(settings->getEnableUnicodeInput() ? true : false);

	// adzm 2009-07-05 - repeater IDs
	if (szRepeaterID) {
		client->SetRepeaterID(szRepeaterID);
	}
	// adzm 2009-08-02
	if (szHost) {
		client->SetHost(szHost);
	}
	client->SetHostPort(port);

	// Start the client
	if (!client->Init(this, socket, auth, shared, clientid))
	{
		// The client will delete the socket for us...
		vnclog.Print(LL_CONNERR, VNCLOG("failed to initialise client object\n"));
		delete client;
		return -1;
	}

	m_clientmap[clientid] = client;
	// Add the client to unauth the client list
	m_unauthClients.push_back(clientid);
	// Notify anyone interested about this event
	DoNotify(WM_SRV_CLIENT_CONNECT, 0, 0);
	vnclog.Print(LL_INTINFO, VNCLOG("AddClient() done\n"));
	return clientid;
}

char* vncDeskThreadError(DWORD code)
{
	// create default message
	static char msg[255];
	_snprintf_s(msg, sizeof msg, "Unknown error %u", static_cast<unsigned int>(code));
	msg[sizeof msg - 1] = 0;

	switch (code)
	{
	case ERROR_DESKTOP_NO_PALETTE:
		return "Unable to determine color palette";
	case ERROR_DESKTOP_INIT_FAILED:
		return "Unable to select input desktop";
	case ERROR_DESKTOP_UNSUPPORTED_PIXEL_ORGANIZATION:
		return "Incompatible graphics device driver (planar pixel format)";
	case ERROR_DESKTOP_UNSUPPORTED_PIXEL_FORMAT:
		return "Unsupported true color pixel format";
	case ERROR_DESKTOP_NO_HOOKWINDOW:
		return "Unable to create hook window";
	case ERROR_DESKTOP_NO_ROOTDC:
		return "Unable to create compatible device context";
	case ERROR_DESKTOP_NO_BITBLT:
		return "Unsupported graphics device driver (no BitBlt)";
	case ERROR_DESKTOP_NO_GETDIBITS:
		return "Unsupported graphics device driver (no GetDIBits)";
	case ERROR_DESKTOP_NO_COMPATBITMAP:
		return "Unable to create compatible bitmap";
	case ERROR_DESKTOP_NO_DISPLAYFORMAT:
		return 	"Unable to get Display format";
	case ERROR_DESKTOP_OUT_OF_MEMORY:
		return "Out of memory";
	case ERROR_DESKTOP_NO_DESKTOPTHREAD:
		return "Unable to create desktop hook thread";
	case ERROR_DESKTOP_NO_DIBSECTION_OR_COMPATBITMAP:
		return "Unable to create device independent bitmap or fallback bitmap";
	default:
		break;
	}
	return msg;
}
BOOL
vncServer::Authenticated(vncClientId clientid)
{
	vncClientList::iterator i;
	BOOL authok = TRUE;
	std::lock_guard l1(m_desktopLock);
	std::lock_guard l2(m_clientsLock);
	vncClient* client = NULL;

	// Search the unauthenticated client list
	for (i = m_unauthClients.begin(); i != m_unauthClients.end(); i++)
	{
		// Is this the right client?
		if ((*i) == clientid)
		{
			client = GetClient(clientid);
			// Yes, so remove the client and add it to the auth list
			m_unauthClients.erase(i);
			// Add the client to the auth list
			m_authClients.push_back(clientid);
			//If we are the only client, we give it mouse access.
			//Other client can take access when the click a mouse button
			if (settings->getCollabo()) {
				if (m_authClients.size() == 1)
					client->SetHasMouse(true);
				else
					client->SetHasMouse(false);
			}
			// Create the screen handler if necessary
			if (m_desktop == NULL) {
				m_desktop = new vncDesktop();
				if (m_desktop == NULL) {
					client->Kill();
					authok = FALSE;
					//m_authClients.erase(i);
					break;
				}
				m_desktop->SelectAllMonitors(settings->getSecondary());

				DWORD startup_status = 0;
				if ((startup_status = m_desktop->Init(this)) != 0) {
					vnclog.Print(LL_INTINFO, VNCLOG("Desktop init failed, unlock in application mode ? \n"));
					client->Kill();
					authok = FALSE;
					delete m_desktop;
					m_desktop = NULL;
					//m_authClients.erase(i);
					break;
				}
			}
			// Tell the client about this new buffer
			client->SetBuffer(&(m_desktop->m_buffer));
			break;
		}
	}

	// Notify anyone interested of this event
	DoNotify(WM_SRV_CLIENT_AUTHENTICATED, 0, 0);

	vnclog.Print(LL_INTINFO, VNCLOG("Authenticated() done\n"));
	vnclog.Print(LL_LOGSCREEN, "Viewer authenticated");
	return authok;
}

void
vncServer::KillClient(vncClientId clientid)
{
	vncClientList::iterator i;
	BOOL done = FALSE;
	std::lock_guard l(m_clientsLock);
	// Find the client in one of the two lists
	for (i = m_unauthClients.begin(); i != m_unauthClients.end(); i++) {
		// Is this the right client?
		if ((*i) == clientid) {
			vnclog.Print(LL_INTINFO, VNCLOG("killing unauth client\n"));

			// Ask the client to die
			vncClient* client = GetClient(clientid);
			client->Kill(true);
			delete client;
			done = TRUE;
			break;
		}
	}
	if (!done) {
		for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
			// Is this the right client?
			if ((*i) == clientid) {
				vnclog.Print(LL_INTINFO, VNCLOG("killing auth client\n"));

				// Yes, so kill it
				vncClient* client = GetClient(clientid);
				client->Kill();

				done = TRUE;
				break;
			}
		}
	}
	vnclog.Print(LL_INTINFO, VNCLOG("KillClient() done\n"));
}

//
// sf@2002 - Kill the client which has the passed name
//
void vncServer::KillClient(LPSTR szClientName)
{
	vncClientList::iterator i;
	std::lock_guard l(m_clientsLock);
	vncClient* pClient = NULL;

	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		pClient = GetClient(*i);
		if (!_stricmp(pClient->GetClientNameName(), szClientName)) { //TOCHECK
			vnclog.Print(LL_INTINFO, VNCLOG("Killing client named: %s\n"), szClientName);
			pClient->Kill();
		}
	}
	vnclog.Print(LL_INTINFO, VNCLOG("KillClient() from name done\n"));
}

bool vncServer::AreThereMultipleViewers()
{
	if (m_authClients.size() <= 1)
		return false;
	else
		return true;
}

void
vncServer::KillAuthClients()
{
	vncClientList::iterator i;
	std::lock_guard l(m_clientsLock);
	// Tell all the authorised clients to die!
	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		vnclog.Print(LL_INTINFO, VNCLOG("killing auth client\n"));

		// Kill the client
		GetClient(*i)->Kill();
	}
	vnclog.Print(LL_INTINFO, VNCLOG("KillAuthClients() done\n"));
}

//
// sf@2002 - Fill the passed ListBox with clients names
//
void vncServer::ListAuthClients(HWND hListBox)
{
	vncClientList::iterator i;
	std::lock_guard l(m_clientsLock);
	SendMessage(hListBox, LB_RESETCONTENT, 0, 0);
	for (i = m_authClients.begin(); i != m_authClients.end(); i++)
	{
		// adzm 2009-07-05
		vncClient* client = GetClient(*i);
		if (client->GetRepeaterID() && (strlen(client->GetRepeaterID()) > 0)) {
			char szDescription[256];
			_snprintf_s(szDescription, 255, "%s - %s", client->GetRepeaterID(), client->GetClientNameName());
			szDescription[255] = '\0';

			SendMessage(hListBox, LB_ADDSTRING, 0, (LPARAM)szDescription);
		}
		else {
			SendMessage(hListBox, LB_ADDSTRING, 0, (LPARAM)client->GetClientNameName());
		}
	}
}

// adzm 2009-07-05
void vncServer::ListUnauthClients(HWND hListBox)
{
	vncClientList::iterator i;
	std::lock_guard l(m_clientsLock);

	SendMessage(hListBox, LB_RESETCONTENT, 0, 0);
	for (i = m_unauthClients.begin(); i != m_unauthClients.end(); i++) {
		// adzm 2009-07-05
		vncClient* client = GetClient(*i);
		if (client->GetRepeaterID() && (strlen(client->GetRepeaterID()) > 0)) {
			char szDescription[256];
			_snprintf_s(szDescription, 255, "%s - %s", client->GetRepeaterID(), client->GetClientNameName());
			szDescription[255] = '\0';

			SendMessage(hListBox, LB_ADDSTRING, 0, (LPARAM)szDescription);
		}
		else {
			SendMessage(hListBox, LB_ADDSTRING, 0, (LPARAM)client->GetClientNameName());
		}
	}
}

//
// sf@2002 - test if there's a slow client connected
// The criteria is a client that has been using a slow
// encoding for more than 10 seconds after its connection
//
bool vncServer::IsThereASlowClient()
{
	vncClientList::iterator i;
	bool fFound = false;
	std::lock_guard l(m_clientsLock);
	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		if (GetClient(*i)->IsSlowEncoding()) {
			if (GetTimeFunction() - GetClient(*i)->GetConnectTime() > 10000) {
				fFound = true;
				break;
			}
			else
				continue;
		}
		else
			continue;
	}
	return fFound;
}

bool vncServer::IsThereAUltraEncodingClient()
{
	vncClientList::iterator i;
	std::lock_guard l(m_clientsLock);
	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		if (GetClient(*i)->IsUltraEncoding()) {
			return true;
		}
	}
	return false;
}

bool vncServer::IsThereAUltra2EncodingClient()
{
	vncClientList::iterator i;
	std::lock_guard l(m_clientsLock);
	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		if (GetClient(*i)->IsUltra2Encoding()) {
			return true;
		}
	}
	return false;
}

bool vncServer::IsEncoderSet()
{
	vncClientList::iterator i;
	std::lock_guard l(m_clientsLock);
	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		if (GetClient(*i)->IsEncoderSet()) {
			return true;
		}
	}
	return false;
}

void
vncServer::KillUnauthClients()
{
	vncClientList::iterator i;
	std::lock_guard l(m_clientsLock);
	// Tell all the authorised clients to die!
	for (i = m_unauthClients.begin(); i != m_unauthClients.end(); i++) {
		vnclog.Print(LL_INTINFO, VNCLOG("killing unauth client\n"));
		GetClient(*i)->Kill(true);
		delete GetClient(*i);
	}
	vnclog.Print(LL_INTINFO, VNCLOG("KillUnauthClients() done\n"));
}

UINT
vncServer::AuthClientCount()
{
	return (UINT)m_authClients.size();
}

UINT
vncServer::UnauthClientCount()
{
	return (UINT)m_unauthClients.size();
}

BOOL
vncServer::UpdateWanted()
{
	vncClientList::iterator i;
	std::lock_guard l(m_clientsLock);
	// Iterate over the authorised clients
	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		if (GetClient(*i)->UpdateWanted())
			return TRUE;
	}
	return FALSE;
}

void
vncServer::WaitUntilAuthEmpty()
{
	std::unique_lock l(m_clientsLock);
	m_clientquitsig.wait(l, [this] { return m_authClients.empty(); });
}

void
vncServer::WaitUntilUnauthEmpty()
{
	std::unique_lock l(m_clientsLock);
	m_clientquitsig.wait(l, [this] { return m_unauthClients.empty(); });
}

// Client info retrieval/setup
vncClient*
vncServer::GetClient(vncClientId clientid)
{
	if ((clientid >= 0) && (clientid < MAX_CLIENTS))
		return m_clientmap[clientid];
	return NULL;
}

vncClientList
vncServer::ClientList()
{
	vncClientList clients;
	std::lock_guard l(m_clientsLock);
	clients = m_authClients;
	return clients;
}

void
vncServer::SetCapability(vncClientId clientid, int capability)
{
	std::lock_guard l(m_clientsLock);
	vncClient* client = GetClient(clientid);
	if (client != NULL)
		client->SetCapability(capability);
}

int
vncServer::GetCapability(vncClientId clientid)
{
	std::lock_guard l(m_clientsLock);
	vncClient* client = GetClient(clientid);
	if (client != NULL)
		return client->GetCapability();
	return 0;
}

const char*
vncServer::GetClientNameName(vncClientId clientid)
{
	std::lock_guard l(m_clientsLock);
	vncClient* client = GetClient(clientid);
	if (client != NULL)
		return client->GetClientNameName();
	return NULL;
}

// RemoveClient should ONLY EVER be used by the client to remove itself.
void
vncServer::RemoveClient(vncClientId clientid)
{
	vncClientList::iterator i;
	BOOL done = FALSE;
	//	vnclog.Print(LL_INTINFO, VNCLOG("Lock1\n"));
	std::lock_guard l1(m_desktopLock);
	//	vnclog.Print(LL_INTINFO, VNCLOG("Lock3\n"));
	{	std::lock_guard l2(m_clientsLock);

	// Find the client in one of the two lists
	for (i = m_unauthClients.begin(); i != m_unauthClients.end(); i++) {
		// Is this the right client?
		if ((*i) == clientid) {
			vnclog.Print(LL_INTINFO, VNCLOG("removing unauthorised client\n"));

			// Yes, so remove the client and kill it
			m_unauthClients.erase(i);
			if (clientid >= 0 && clientid < 512) m_clientmap[clientid] = NULL;
			done = TRUE;
			break;
		}
	}
	if (!done) {
		for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
			// Is this the right client?
			if ((*i) == clientid) {
				// Yes, so remove the client and kill it
				m_authClients.erase(i);
				if (clientid >= 0 && clientid < 512) m_clientmap[clientid] = NULL;

				done = TRUE;
				break;
			}
		}
	}

	// Signal that a client has quit
	m_clientquitsig.notify_all();
	} // Unlock the clientLock

	// Are there any authorised clients connected?
	if (m_authClients.empty() && (m_desktop != NULL)) {
		// sf@2007 - Do not lock/logoff even if required when UltraVNC Server autorestarts (on desktop change (Windows XP FUS / Windows Vista))
		if (!settings->AutoRestartFlag() && !OS_Shutdown) {
			// Are there locksettings set?
			if (settings->getLockSettings() == 1 || settings->getClearconsole()) {
				// Yes - lock the machine on disconnect!
				LockWorkStation();
			}
			else if (settings->getLockSettings() > 1) {
				char username[UNLEN + 1];

				processHelper::CurrentUser((char*)&username, sizeof(username));
				if (strcmp(username, "") != 0) {
					// Yes - force a user logoff on disconnect!
					if (!ExitWindowsEx(EWX_LOGOFF, 0))
						vnclog.Print(LL_CONNERR, VNCLOG("client disconnect - failed to logoff user!\n"));
				}
			}
			if (settings->RunningFromExternalService() && settings->getRdpmode()) {
				fShutdownOrdered = true;
				vnclog.Print(LL_CONNERR, VNCLOG("last client disconnect - restart server for rdpmode\n"));
			}
		}
		// Delete the screen server
		delete m_desktop;
		m_desktop = NULL;
		vnclog.Print(LL_STATE, VNCLOG("desktop deleted\n"));
	}
	// Notify anyone interested of the change
	DoNotify(WM_SRV_CLIENT_DISCONNECT, 0, 0);
	vnclog.Print(LL_INTINFO, VNCLOG("RemoveClient() done\n"));
}

// NOTIFICATION HANDLING!

// Connect/disconnect notification
BOOL
vncServer::AddNotify(HWND hwnd)
{
	std::lock_guard l(m_clientsLock_notifyList);
	// Add the window handle to the list
	m_notifyList.push_front(hwnd);
	return TRUE;
}

BOOL
vncServer::RemNotify(HWND hwnd)
{
	std::lock_guard l(m_clientsLock_notifyList);
	// Remove the window handle from the list
	vncNotifyList::iterator i;
	for (i = m_notifyList.begin(); i != m_notifyList.end(); i++) {
		if ((*i) == hwnd) {
			// Found the handle, so remove it
			m_notifyList.erase(i);
			return TRUE;
		}
	}
	return FALSE;
}

// Send a notification message
void
vncServer::DoNotify(UINT message, WPARAM wparam, LPARAM lparam)
{
	std::lock_guard l(m_clientsLock_notifyList);
	// Send the given message to all the notification windows
	vncNotifyList::iterator i;
	for (i = m_notifyList.begin(); i != m_notifyList.end(); i++) {
		PostMessage((*i), message, wparam, lparam);
	}
}

void
vncServer::UpdateMouse()
{
	vncClientList::iterator i;
	std::lock_guard l(m_clientsLock);
	// Post this mouse update to all the connected clients
	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		// Post the update
		GetClient(*i)->UpdateMouse();
	}
}

// adzm - 2010-07 - Extended clipboard
void
vncServer::UpdateClipTextEx(HWND hwndOwner, vncClient* excludeClient)
{
	ClipboardData clipboardData;
	ClipboardData extendedData;
	bool loaded = clipboardData.Load(hwndOwner);
	bool extendedLoaded = extendedData.Load(hwndOwner, true);
	if (loaded || extendedLoaded) {
		vncClientList::iterator i;
		std::lock_guard l(m_clientsLock);
		// Post this update to all the connected clients
		for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
			// Post the update
			vncClient* client = GetClient(*i);
			if (client != excludeClient) {
				if (client->SupportsExtendedClipboard()) {
					if (extendedLoaded)
						client->UpdateClipTextEx(extendedData);
				} else if (loaded) {
					client->UpdateClipTextEx(clipboardData);
				}
			}
		}
	}
}

void
vncServer::UpdateCursorShape()
{
	vncClientList::iterator i;
	std::lock_guard l(m_clientsLock);
	// Post this update to all the connected clients
	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		// Post the update
		GetClient(*i)->UpdateCursorShape();
	}
}

void
vncServer::UpdatePalette()
{
	vncClientList::iterator i;
	std::lock_guard l(m_clientsLock);
	// Post this update to all the connected clients
	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		// Post the update
		GetClient(*i)->UpdatePalette();
	}
}

void
vncServer::UpdateLocalFormat(bool lock)
{
	vncClientList::iterator i;
	std::lock_guard l(m_clientsLock);
	// Post this update to all the connected clients
	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		// Post the update
		GetClient(*i)->UpdateLocalFormat(lock);
	}
}

void
vncServer::UpdateLocalClipText(LPSTR text)
{
	//	vnclog.Print(LL_INTINFO, VNCLOG("Lock5\n"));
	std::lock_guard l(m_desktopLock);
	if (m_desktop != NULL)
		m_desktop->SetClipText(text);
}

// adzm - 2010-07 - Extended clipboard
void
vncServer::UpdateLocalClipTextEx(ExtendedClipboardDataMessage& extendedClipboardDataMessage, vncClient* sourceClient)
{
	ClipboardData data;
	bool restored;
	{
		std::lock_guard l(m_desktopLock);
		restored = m_desktop != NULL && m_desktop->SetClipTextEx(extendedClipboardDataMessage, data);
	}
	if (restored) {
		if (sourceClient)
			sourceClient->AcceptClipboardData(data);
		UpdateClipTextEx(NULL, sourceClient);
	}
}

// Name and port number handling
void
vncServer::SetName(const char* name)
{
	// Set the name of the desktop
	if (m_name != NULL) {
		free(m_name);
		m_name = NULL;
	}
	m_name = _strdup(name);
}

void
vncServer::SetPort(const UINT port_rfb)
{
	if (m_port != port_rfb) {
		m_port = port_rfb;

		// If there is already a listening socket then close and re-open it...
		BOOL socketon = SockConnected();
		EnableConnections(socketon);
	}
}

// Remote input handling
void
vncServer::EnableRemoteInputs(BOOL enable)
{
	settings->setEnableRemoteInputs(enable);
	vncClientList::iterator i;
	std::lock_guard l(m_clientsLock);
	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		GetClient(*i)->EnableKeyboard(settings->getEnableRemoteInputs());
		GetClient(*i)->EnablePointer(settings->getEnableRemoteInputs());
		GetClient(*i)->EnableGii(settings->getEnableRemoteInputs());
	}
}

void
vncServer::EnableJapInput(BOOL enable)
{
	settings->setEnableJapInput(enable);
	vncClientList::iterator i;
	std::lock_guard l(m_clientsLock);
	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		GetClient(*i)->EnableJap(settings->getEnableJapInput() ? true : false);
	}
}


void
vncServer::ForceCursorShape(BOOL enable)
{
	settings->setForceCursorShape(enable);
	vncClientList::iterator i;
	std::lock_guard l(m_clientsLock);
	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		GetClient(*i)->ForceCursorShape(settings->getForceCursorShape() ? true : false);
	}
}

void
vncServer::EnableUnicodeInput(BOOL enable)
{
	settings->setEnableUnicodeInput(enable);
	vncClientList::iterator i;
	std::lock_guard l(m_clientsLock);
	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		GetClient(*i)->EnableUnicode(settings->getEnableUnicodeInput() ? true : false);
	}
}

void
vncServer::KillSockConnect()
{
	if (m_socketConn != NULL)
		delete m_socketConn;
	m_socketConn = NULL;
}

// Socket connection handling
BOOL
vncServer::EnableConnections(BOOL On)
{
	// Are we being asked to switch socket connects on or off?
	if (On) {
		// Is there a listening socket?
		if (m_socketConn == NULL) {
			m_socketConn = new vncSockConnect();
			if (m_socketConn == NULL)
				return FALSE;

			// Are we to use automatic port selection?
			if (settings->getAutoPortSelect()) {
				BOOL ok = FALSE;

				// Yes, so cycle through the ports, looking for a free one!
				for (int i = 0; i < 99; i++) {
					m_port = DISPLAY_TO_PORT(i);

					vnclog.Print(LL_CLIENTS, VNCLOG("trying port number %d\n"), m_port);

					// Attempt to connect to the port
					VSocket tempsock;
					BOOL result;
					if (settings->getIPV6())
						result = !tempsock.CreateConnect("localhost", m_port);
					else
						result = tempsock.Create() && !tempsock.Connect("localhost", m_port);
					if (result)	{
						// Couldn't connect, so this port is probably usable!
						if (m_socketConn->Init(this, m_port)) {
							ok = TRUE;
							break;
						}
					}

				}
				if (!ok) {
					delete m_socketConn;
					m_socketConn = NULL;
					return FALSE;
				}
			}
			else {
				// No autoportselect
				if (!m_socketConn->Init(this, m_port)) {
					delete m_socketConn;
					m_socketConn = NULL;
					return FALSE;
				}
			}
		}
	}
	else {
		// Is there a listening socket?
		if (m_socketConn != NULL) {
			// *** JNW - Trying to fix up a lock-up when the listening socket closes
			vnclog.Print(LL_INTINFO, VNCLOG("KillAuthClients() fix up a lock-up \n"));
			KillAuthClients();
			KillUnauthClients();
			WaitUntilAuthEmpty();
			WaitUntilUnauthEmpty();

			// Close the socket
			delete m_socketConn;
			m_socketConn = NULL;
		}
	}

	return TRUE;
}

// A recreated vncMenu must not rebind, even after a failed bind.
void
vncServer::ApplyStartupSettings()
{
	if (m_settingsApplied)
		return;
	m_settingsApplied = true;
	if (!settings->getAutoPortSelect())
		m_port = settings->getPortNumber();
	if (!EnableConnections(settings->getEnableConnections()))
		vnclog.Print(LL_CONNERR, VNCLOG("failed to listen on port %u\n"), m_port);
}

BOOL
vncServer::SockConnected()
{
	return m_socketConn != NULL;
}

BOOL
vncServer::SetLoopbackOnly(BOOL loopbackOnly)
{
	if (loopbackOnly != settings->getLoopbackOnly()) {
		settings->setLoopbackOnly(loopbackOnly);
		BOOL socketConn = SockConnected();
		EnableConnections(socketConn);
	}
	return TRUE;
}

BOOL vncServer::SendExtraMouse()
{
	return m_fSendExtraMouse;
}

void
vncServer::GetScreenInfo(int& width, int& height, int& depth)
{
	rfbServerInitMsg scrinfo;
	//	vnclog.Print(LL_INTINFO, VNCLOG("Lock6\n"));
	std::lock_guard l(m_desktopLock);

	//vnclog.Print(LL_INTINFO, VNCLOG("GetScreenInfo called\n"));

	// Is a desktop object currently active?
	// No, so create a dummy desktop and interrogate it
	if (m_desktop == NULL) {
		HDC				hrootdc;
		hrootdc = GetDC(NULL);
		if (hrootdc == NULL) {
			vnclog.Print(LL_INTERR, VNCLOG("Failed rootdc \n"));
			scrinfo.framebufferWidth = 0;
			scrinfo.framebufferHeight = 0;
			scrinfo.format.bitsPerPixel = 0;
		}
		else {
			scrinfo.framebufferWidth = GetDeviceCaps(hrootdc, HORZRES);
			scrinfo.framebufferHeight = GetDeviceCaps(hrootdc, VERTRES);
			HBITMAP membitmap = CreateCompatibleBitmap(hrootdc, scrinfo.framebufferWidth, scrinfo.framebufferHeight);
			if (membitmap == NULL) {
				scrinfo.framebufferWidth = 0;
				scrinfo.framebufferHeight = 0;
				scrinfo.format.bitsPerPixel = 0;
			}
			else {
				struct _BMInfo {
					BOOL			truecolour;
					BITMAPINFO		bmi;
					// Colormap info - comes straight after BITMAPINFO - **HACK**
					RGBQUAD			cmap[256];
				} m_bminfo;
				int result;
				HDC				hmemdc;
				memset(&m_bminfo, 0, sizeof(m_bminfo));
				m_bminfo.bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
				m_bminfo.bmi.bmiHeader.biBitCount = 0;
				hmemdc = CreateCompatibleDC(hrootdc);
				if (hmemdc == NULL) {
					scrinfo.framebufferWidth = 0;
					scrinfo.framebufferHeight = 0;
					scrinfo.format.bitsPerPixel = 0;
				}
				else {
					result = ::GetDIBits(hmemdc, membitmap, 0, 1, NULL, &m_bminfo.bmi, DIB_RGB_COLORS);
					if (result == 0) {
						scrinfo.framebufferWidth = 0;
						scrinfo.framebufferHeight = 0;
						scrinfo.format.bitsPerPixel = 0;
					}
					else {
						result = ::GetDIBits(hmemdc, membitmap, 0, 1, NULL, &m_bminfo.bmi, DIB_RGB_COLORS);
						if (result == 0) {
							scrinfo.framebufferWidth = 0;
							scrinfo.framebufferHeight = 0;
							scrinfo.format.bitsPerPixel = 0;
						}
						else {
							scrinfo.format.bitsPerPixel = (CARD8)(m_bminfo.bmi.bmiHeader.biBitCount);
							if (scrinfo.format.bitsPerPixel == 24) scrinfo.format.bitsPerPixel = 32;
						}
					}//result
					if (hmemdc != NULL) DeleteDC(hmemdc);
				}//memdc
				if (membitmap != NULL) DeleteObject(membitmap);
			}//membitmap
			if (hrootdc != NULL) ReleaseDC(NULL, hrootdc);
		}//rootdc
	}
	else {
		m_desktop->FillDisplayInfo(&scrinfo);
	}

	// Get the info from the scrinfo structure
	width = scrinfo.framebufferWidth;
	height = scrinfo.framebufferHeight;
	depth = scrinfo.format.bitsPerPixel;
}

void vncServer::SetAuthHosts(const char* hostlist) {
	std::lock_guard l(m_clientsLock);

	if (hostlist == 0) {
		vnclog.Print(LL_INTINFO, VNCLOG("authhosts cleared\n"));
		settings->setAuthhosts("");
		return;
	}

	settings->setAuthhosts(_strdup(hostlist));
}

char* vncServer::AuthHosts() {
	std::lock_guard l(m_clientsLock);
	return _strdup(settings->getAuthhosts());
}

vncServer::AcceptQueryReject
vncServer::VerifyHost(const char* hostname) {
	std::lock_guard l(m_clientsLockBlackList);

	// Has a hostname been specified?
	if (hostname == 0) {
		vnclog.Print(LL_INTWARN, VNCLOG("verify failed - null hostname\n"));
		return vncServer::aqrReject;
	}

	// -=- Is the specified host blacklisted?
	vncServer::BlacklistEntry* current = m_blacklist;
	vncServer::BlacklistEntry* previous = 0;
	SYSTEMTIME					systime;
	FILETIME					ftime;
	LARGE_INTEGER				now;

	// Get the current time as a 64-bit value
	GetSystemTime(&systime);
	SystemTimeToFileTime(&systime, &ftime);
	now.LowPart = ftime.dwLowDateTime; now.HighPart = ftime.dwHighDateTime;
	now.QuadPart /= 10000000; // Convert it into seconds

	while (current) {
		// Has the blacklist entry timed out?
		if ((now.QuadPart - current->_lastRefTime.QuadPart) > 0) {
			// Yes. Is it a "blocked" entry?
			if (current->_blocked) {
				// Yes, so unblock it & re-set the reference time
				current->_blocked = FALSE;
				current->_lastRefTime.QuadPart = now.QuadPart + 10;
			}
			else {
				// No, so remove it
				if (previous)
					previous->_next = current->_next;
				else
					m_blacklist = current->_next;
				vncServer::BlacklistEntry* next = current->_next;
				free(current->_machineName);
				delete current;
				current = next;
				continue;
			}
		}

		// Is this the entry we're interested in?
		if ((_stricmp(current->_machineName, hostname) == 0) &&
			(current->_blocked)) {
			// Machine is blocked, so just reject it
			vnclog.Print(LL_CONNERR, VNCLOG("client %s rejected due to blacklist entry\n"), hostname);

			return vncServer::aqrReject;
		}

		previous = current;
		current = current->_next;
	}

	const bool inGrace = (GetTickCount() - startTime) < settings->getQueryDisableTime() * 1000;
	switch (host_rules::Match(hostname, settings->getAuthhosts(), settings->getQuerySetting(), inGrace)) {
	case host_rules::Result::Accept: return aqrAccept;
	case host_rules::Result::Query: return aqrQuery;
	case host_rules::Result::Reject: return aqrReject;
	}
	return aqrReject;
}

void
vncServer::AddAuthHostsBlacklist(const char* machine) {
	std::lock_guard l(m_clientsLockBlackList);
	// -=- Is the specified host blacklisted?
	vncServer::BlacklistEntry* current = m_blacklist;
	// Get the current time as a 64-bit value
	SYSTEMTIME					systime;
	FILETIME					ftime;
	LARGE_INTEGER				now;
	GetSystemTime(&systime);
	SystemTimeToFileTime(&systime, &ftime);
	now.LowPart = ftime.dwLowDateTime; now.HighPart = ftime.dwHighDateTime;
	now.QuadPart /= 10000000; // Convert it into seconds

	while (current) {
		// Is this the entry we're interested in?
		if (_stricmp(current->_machineName, machine) == 0) {
			// If the host is already blocked then ignore
			if (current->_blocked)
				return;

			// Set the RefTime & failureCount
			current->_lastRefTime.QuadPart = now.QuadPart + 10 * current->_failureCount;
			current->_failureCount++;

			if (current->_failureCount > 5) {
				current->_blocked = TRUE;
				vnclog.Print(LL_LOGSCREEN, "%s Blacklisten failed passwords %d \n", current->_machineName, current->_failureCount);
			}
			return;
		}
		current = current->_next;
	}
	// Didn't find the entry
	current = new vncServer::BlacklistEntry;
	current->_blocked = FALSE;
	current->_failureCount = 0;
	current->_lastRefTime.QuadPart = now.QuadPart + 10;
	current->_machineName = _strdup(machine);
	current->_next = m_blacklist;
	m_blacklist = current;
}

void
vncServer::RemAuthHostsBlacklist(const char* machine) {
	std::lock_guard l(m_clientsLockBlackList);
	// -=- Is the specified host blacklisted?
	vncServer::BlacklistEntry* current = m_blacklist;
	vncServer::BlacklistEntry* previous = 0;
	while (current) {
		// Is this the entry we're interested in?
		if (_stricmp(current->_machineName, machine) == 0) {
			if (previous)
				previous->_next = current->_next;
			else
				m_blacklist = current->_next;
			vncServer::BlacklistEntry* next = current->_next;
			free(current->_machineName);
			delete current;
			current = next;
			continue;
		}
		previous = current;
		current = current->_next;
	}
}

// Modef rdv@202
void
vncServer::SetNewSWSize(long w, long h, BOOL desktop)
{
	vncClientList::iterator i;
	std::lock_guard l(m_clientsLock);
	// Post this screen size update to the connected clients that support it
	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		vncClient* client = GetClient(*i);
		if (!client->SupportsNewFBSize()) {
			vnclog.Print(LL_INTINFO, VNCLOG("Client does not support desktop resize, skipping\n"));
			continue;
		}
		if (!client->SetNewSWSize(w, h, desktop)) {
			vnclog.Print(LL_INTINFO, VNCLOG("Unable to set new desktop size\n"));
			KillClient(*i);
		}
	}
}

void
vncServer::SetBufferOffset(int x, int y)
{
	vncClientList::iterator i;
	std::lock_guard l(m_clientsLock);
	// Post this screen size update to all the connected clients
	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		// Post the update
		GetClient(*i)->SetBufferOffset(x, y);
	}
}

void
vncServer::InitialUpdate(bool value)
{
	vncClientList::iterator i;
	std::lock_guard l(m_clientsLock);
	// Post this screen size update to all the connected clients
	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		// Post the update
		GetClient(*i)->InitialUpdate(value);
	}
}

void
vncServer::SetScreenOffset(int x, int y, bool single_display)
{
	vncClientList::iterator i;
	std::lock_guard l(m_clientsLock);
	// Post this screen size update to all the connected clients
	for (i = m_authClients.begin(); i != m_authClients.end(); i++)
	{
		// Post the update
		GetClient(*i)->SetScreenOffset(x, y, single_display);
	}
}

//
// sgf@2002 - for now, we disable cache rects when more than one client
//
void vncServer::DisableCacheForAllClients()
{
	vncClientList::iterator i;
	std::lock_guard l(m_clientsLock);

	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		GetClient(*i)->EnableCache(FALSE);
	}
}

void
vncServer::Clear_Update_Tracker() {
	vncClientList::iterator i;
	std::lock_guard l(m_clientsLock);
	// Post this update to all the connected clients
	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		GetClient(*i)->Clear_Update_Tracker();
	}
}

void vncServer::RefreshLocalInputBlock()
{
	std::lock_guard lock(m_desktopLock);
	if (m_desktop)
		m_desktop->RefreshLocalInputBlock();
}

void vncServer::EnableXRichCursor(BOOL fEnable)
{
	m_fXRichCursor = fEnable;
}

void
vncServer::SetNoScreensaver(BOOL NoScreensaver)
{
	if (m_desktop)
		m_desktop->PreventScreensaver(true);
}

BOOL
vncServer::All_clients_initialalized() {
	vncClientList::iterator i;
	// Post this update to all the connected clients
	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		if (!GetClient(*i)->client_settings_passed)
			return false;
	}
	return true;
}

BOOL
vncServer::AnyClientSupportsResize() {
	vncClientList::iterator i;
	std::lock_guard l(m_clientsLock);
	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		if (GetClient(*i)->SupportsNewFBSize())
			return TRUE;
	}
	return FALSE;
}

void
vncServer::initialCapture_done() {
	vncClientList::iterator i;
	std::lock_guard l(m_clientsLock);
	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		GetClient(*i)->InitialCaptureDone();
	}
}

void
vncServer::TriggerUpdate() {
	std::lock_guard l1(m_desktopLock);
	std::lock_guard l(m_clientsLock);
	vncClientList::iterator i;
	// Post this update to all the connected clients
	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		GetClient(*i)->TriggerUpdate();
	}
}

void
vncServer::SetHasMouse()
{
	vncClientList::iterator i;
	std::lock_guard l(m_clientsLock);
	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		if (GetClient(*i)->ask_mouse == true) {
			GetClient(*i)->SetHasMouse(true);
			GetClient(*i)->ask_mouse = false;
		}
		else
			GetClient(*i)->SetHasMouse(false);
	}
}

DWORD WINAPI retryThread(LPVOID lpParam)
{
	vncServer* pIface = (vncServer*)lpParam;
	pIface->actualRetryThread();
	return true;
}

void vncServer::AutoConnectRetry()
{
	//Start thread if not running
	if (m_fAutoReconnect && !fShutdownOrdered) {
		vnclog.Print(LL_INTINFO, VNCLOG("AutoConnectRetry(): started\n"));
		if (retryThreadHandle != NULL) {
			DWORD dwWait = WaitForSingleObject(retryThreadHandle, 0);
			if (dwWait == WAIT_OBJECT_0) {
				CloseHandle(retryThreadHandle);
				DWORD dwTId;
				retryThreadHandle = CreateThread(NULL, 0, retryThread, pThis, 0, &dwTId);
			}
			else if (dwWait == WAIT_TIMEOUT) {
				// thread still running
			}
		}
		else {
			DWORD dwTId;
			retryThreadHandle = CreateThread(NULL, 0, retryThread, pThis, 0, &dwTId);
		}
	}
}

void vncServer::actualRetryThread()
{
	while (m_fAutoReconnect && strlen(m_szAutoReconnectAdr) > 0 && !fShutdownOrdered)
	{
		vnclog.Print(LL_INTINFO, VNCLOG("Attempting AutoReconnect....\n"));
		retrysock = new VSocket;
		if (retrysock) {
			// Connect out to the specified host on the UltraVNC Viewer listen port
			bool result;
			if (settings->getIPV6())
				result = retrysock->CreateConnect(m_szAutoReconnectAdr, m_AutoReconnectPort);
			else {
				retrysock->Create();
				result = retrysock->Connect(m_szAutoReconnectAdr, m_AutoReconnectPort);
			}

			if (result) {
				if (strlen(m_szAutoReconnectId) > 0) {
					retrysock->Send(m_szAutoReconnectId, 250);
					retrysock->SetTimeout(0);
					// adzm 2009-07-05 - repeater IDs
					// Add the new client to this server
					AddClient(retrysock, !settings->getReverseAuthRequired(), TRUE, 0, NULL, m_szAutoReconnectId, m_szAutoReconnectAdr, m_AutoReconnectPort, true);
					vnclog.Print(LL_INTINFO, VNCLOG("leaving reconnectThread....\n"));
					return;
				}
				else {
					// Add the new client to this server
					// adzm 2009-08-02
					AddClient(retrysock, !settings->getReverseAuthRequired(), TRUE, 0, NULL, NULL, m_szAutoReconnectAdr, m_AutoReconnectPort, true);
					vnclog.Print(LL_INTINFO, VNCLOG("leaving reconnectThread....\n"));
					return;
				}
			}
			else {
				vnclog.Print(LL_INTINFO, VNCLOG("connect failed, waitin 5 sec to retry....\n"));
				delete retrysock;	//retry
				retrysock = NULL;
				if (m_fAutoReconnect && strlen(m_szAutoReconnectAdr) > 0 && !fShutdownOrdered)
					Sleep(5000);
			}
		}
	}
	vnclog.Print(LL_INTINFO, VNCLOG("leaving reconnectThread....\n"));
}

void vncServer::NotifyClients_InputStateChange()
{
	std::lock_guard l(m_clientsLock);
	vncClient* client = NULL;
	vncClientList::iterator i;
	for (i = m_unauthClients.begin(); i != m_unauthClients.end(); i++) {
		client = GetClient(*i);
		if (!client)
			continue;
		client->RequestInputStateUpdate();
	}
	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		// Is this the right client?
		client = GetClient(*i);
		if (!client)
			continue;
		client->RequestInputStateUpdate();
	}
}

void vncServer::StopReconnectAll()
{
	std::lock_guard l(m_clientsLock);
	vncClient* client = NULL;
	vncClientList::iterator i;
	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		// Is this the right client?
		client = GetClient(*i);
		if (!client)
			continue;

		client->m_Autoreconnect = false;
	}
}

char* vncServer::getInfoMsg()
{
	vncClientList::iterator i;
	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		// Is this the right client?
		if (strlen(GetClient(*i)->infoMsg) > 0)
			return GetClient(*i)->infoMsg;
	}
	return "";
}

short vncServer::getOldestViewer()
{
	std::lock_guard l(m_clientsLock);
	short clientId = 0;
	DWORD timing = 0;
	vncClientList::iterator i;
	for (i = m_authClients.begin(); i != m_authClients.end(); i++) {
		if (!GetClient(*i))
			continue;
		if (timing == 0 || GetClient(*i)->getTiming() < timing) {
			timing = GetClient(*i)->getTiming();
			clientId = GetClient(*i)->GetClientId();
		}
	}
	return clientId;
}

UINT vncServer::getNumberViewers()
{
	return  m_authClients.size();
}

UINT vncServer::QueryAccept()
{
	if (settings->getQuerySetting() == 2)
		return 0;
	else
		return settings->getQueryAccept();
};

UINT vncServer::QueryAcceptForSave()
{
	return settings->getQueryAccept();
};

UINT vncServer::QueryAcceptLocked()
{
	if (settings->getQueryAccept() == 2)
		return 0;
	else
		return 1;
};

void vncServer::SetAutoPortSelect(const BOOL autoport)
{
	if (autoport)
		EnableConnections(SockConnected());
};

