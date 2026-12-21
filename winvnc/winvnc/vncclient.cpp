// This file is part of UltraVNC
// https://github.com/ultravnc/UltraVNC
// https://uvnc.com/
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// SPDX-FileCopyrightText: Copyright (C) 2002-2025 UltraVNC Team Members. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999-2002 Vdacc-VNC & eSVNC Projects. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 2015 D. R. Commander. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 2000-2002 Const Kaplinsky. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 2002 RealVNC Ltd. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999 AT&T Laboratories Cambridge. All Rights Reserved.
//


// vncClient.cpp

// The per-client object. This object takes care of all per-client stuff,
// such as socket input and buffering of updates.

// vncClient class handles the following functions:
// - Recieves requests from the connected client and
//   handles them
// - Handles incoming updates properly, using a vncBuffer
//   object to keep track of screen changes
// It uses a vncBuffer and is passed the vncDesktop and
// vncServer to communicate with.

// Includes
#include "stdhdrs.h"
#include "common/branding.h"

#ifndef MOUSEEVENTF_HWHEEL
#define MOUSEEVENTF_HWHEEL 0x01000
#endif

#include <string>
#include <sstream>
#include "resource.h"

// Custom
#include "vncserver.h"
#include "vncclient.h"
#include "vsocket.h"
#include "vncdesktop.h"
#include "rfbRegion.h"
#include "vncbuffer.h"
#include "vncpasswd.h"
#include "vncacceptdialog.h"
#include "vnckeymap.h"
#include "vncmenu.h"

#include "rfb/HighResolutionWheel.h"
#include "FileTransferRefusal.h"
#include "vncauth.h"


#include <zlib.h>
#include <zstd.h>

#include "mmsystem.h" // sf@2002
#include "sys/types.h"
#include "sys/stat.h"

#include <string>
#include <iterator>
#include <shlobj.h>
#include <userenv.h>
#include <wtsapi32.h>
#include "vncOSVersion.h"
#include "common/win32_helpers.h"
#include <tchar.h>
#include "SettingsManager.h"
#include "credentials.h"
#include "winvnc.h"
using namespace std;


#define DWEXTRA_VNC_REMOTE  0x564e4300

int getinfo(char mytext[1024]);
extern bool PreConnect;
int PreConnectID = 0;

// Returns true if the supplied peer address is a loopback address.
// Only the addresses actually returned by VSocket::GetPeerName
// for IPv4/IPv6 loopback are recognised here.
static bool IsLoopbackAddress(const char* addr)
{
	if (addr == NULL)
		return false;
	if (_stricmp(addr, "127.0.0.1") == 0)
		return true;
	if (_stricmp(addr, "::1") == 0)
		return true;
	// IPv4-mapped IPv6 loopback, e.g. when an IPv6-mode socket accepts an IPv4 peer.
	if (_stricmp(addr, "::ffff:127.0.0.1") == 0)
		return true;
	return false;
}

#include "Localization.h" // Act : add localization on messages

// vncClient update thread class

BOOL
vncClientUpdateThread::Init(vncClient* client)
{
	vnclog.Print(LL_INTINFO, VNCLOG("init update thread\n"));
	m_client = client;
	std::lock_guard l(m_client->GetUpdateLock());
	m_active = TRUE;
	m_enable = m_client->m_disable_protocol == 0;
	try {
		m_thread = std::thread(&vncClientUpdateThread::run, this);
	}
	catch (const std::system_error& e) {
		vnclog.Print(LL_INTERR, VNCLOG("failed to start update thread: %s\n"), e.what());
		return FALSE;
	}
	return TRUE;
}

vncClientUpdateThread::~vncClientUpdateThread()
{
	m_client->m_updatethread = NULL;
}

void
vncClientUpdateThread::Trigger()
{
	// ALWAYS lock client UpdateLock before calling this!
	// Only trigger an update if protocol is enabled
	if (m_client->m_disable_protocol == 0) {
		m_signal.notify_one();
	}
}

void
vncClientUpdateThread::Kill()
{
	std::lock_guard l(m_client->GetUpdateLock());
	m_active = FALSE;
	m_signal.notify_one();
}

void
vncClientUpdateThread::EnableUpdates(BOOL enable)
{
	// ALWAYS call this with the UpdateLock held!
	m_enable = enable;
	m_signal.notify_one();
}

extern bool g_DesktopThread_running;

void
vncClientUpdateThread::run()
{
	rfb::SimpleUpdateTracker update;
	rfb::Region2D clipregion;
	// adzm - 2010-07 - Extended clipboard
	//char *clipboard_text = 0;
	update.enable_copyrect(true);
	BOOL send_palette = FALSE;
	const int UPDATE_INTERVAL = 40;
	first_run = true;

	vnclog.Print(LL_INTINFO, VNCLOG("starting update thread\n"));
	while (g_DesktopThread_running && m_client->cl_connected)
	{
		{
			std::unique_lock l(m_client->GetUpdateLock());
			m_client->m_incr_rgn.assign_union(clipregion);
			// We block as long as updates are disabled, or the client
			// isn't interested in them, unless this thread is killed.

			if (first_run) {
				while (m_active && (!m_enable || (
					m_client->m_update_tracker.get_changed_region().intersect(m_client->m_incr_rgn).is_empty() &&
					m_client->m_update_tracker.get_copied_region().intersect(m_client->m_incr_rgn).is_empty() &&
					m_client->m_update_tracker.get_cached_region().intersect(m_client->m_incr_rgn).is_empty() &&
					// adzm - 2010-07 - Extended clipboard
					!(m_client->m_clipboard.m_bNeedToProvide || m_client->m_clipboard.m_bNeedToNotify) &&
					!m_client->m_cursor_pos_changed // nyama/marscha - PointerPos
					))) {
					// Wait to be kicked into action
					m_signal.wait(l);
					first_run = false;
				}
			}
			else {
				while (m_active && (!m_enable || (
					m_client->m_update_tracker.get_changed_region().intersect(m_client->m_incr_rgn).is_empty() &&
					m_client->m_update_tracker.get_copied_region().intersect(m_client->m_incr_rgn).is_empty() &&
					m_client->m_update_tracker.get_cached_region().intersect(m_client->m_incr_rgn).is_empty() &&
					!m_client->m_encodemgr.IsCursorUpdatePending() &&
					// adzm - 2010-07 - Extended clipboard
					!(m_client->m_clipboard.m_bNeedToProvide || m_client->m_clipboard.m_bNeedToNotify) &&
					!m_client->m_NewSWUpdateWaiting &&
					!m_client->m_cursor_pos_changed // nyama/marscha - PointerPos
					))) {
					if (!m_client->cl_connected) return;
					if (m_signal.wait_for(l, std::chrono::milliseconds(UPDATE_INTERVAL * 100)) == std::cv_status::timeout
						&& g_DesktopThread_running)
						m_client->TriggerUpdate();
					if (!m_client->cl_connected) return;
				}
			}
			// If the thread is being killed then quit
			if (!m_active)
				break;
			clipregion = m_client->m_incr_rgn;
			m_client->m_incr_rgn.clear();

			// sf@2002
			// New scale requested, we do it before sending the next Update
			if (m_client->fNewScale)
			{
				// Send the new framebuffer size to the client
				rfb::Rect ViewerSize = m_client->m_encodemgr.m_buffer->GetViewerSize();

				// Copyright (C) 2001 - Harakan software
				if (m_client->m_fPalmVNCScaling)
				{
					rfb::Rect ScreenSize = m_client->m_encodemgr.m_buffer->GetSize();
					rfbPalmVNCReSizeFrameBufferMsg rsfb = { 0 };

					rsfb.type = rfbPalmVNCReSizeFrameBuffer;
					rsfb.desktop_w = Swap16IfLE(ScreenSize.br.x);
					rsfb.desktop_h = Swap16IfLE(ScreenSize.br.y);
					rsfb.buffer_w = Swap16IfLE(ViewerSize.br.x);
					rsfb.buffer_h = Swap16IfLE(ViewerSize.br.y);
					std::lock_guard l(m_client->GetUpdateLock());
					m_client->m_socket->SendExact((char*)&rsfb,
						sz_rfbPalmVNCReSizeFrameBufferMsg);
				}
				else // eSVNC-UltraVNC Scaling
				{
					rfbResizeFrameBufferMsg rsmsg;
					memset(&rsmsg, 0, sizeof(rfbResizeFrameBufferMsg));
					rsmsg.type = rfbResizeFrameBuffer;
					rsmsg.framebufferWidth = Swap16IfLE(ViewerSize.br.x);
					rsmsg.framebufferHeigth = Swap16IfLE(ViewerSize.br.y);
					std::lock_guard l(m_client->GetUpdateLock());
					m_client->m_socket->SendExact((char*)&rsmsg,
						sz_rfbResizeFrameBufferMsg);
					m_client->m_ScaledScreen = m_client->m_encodemgr.m_buffer->GetViewerSize();
					m_client->m_nScale = m_client->m_encodemgr.m_buffer->GetScale();
				}

				m_client->m_encodemgr.m_buffer->ClearCache();
				m_client->fNewScale = false;
				m_client->m_fPalmVNCScaling = false;

				// return 0;
			}

			// Has the palette changed?
			send_palette = m_client->m_palettechanged;
			m_client->m_palettechanged = FALSE;

			// Get the update details from the update tracker
			m_client->m_update_tracker.flush_update(update, clipregion);

			m_client->m_cursor_update_pending = m_client->m_encodemgr.WasCursorUpdatePending();

			if (!m_client->m_cursor_update_sent && !m_client->m_cursor_update_pending) {
				if (m_client->m_mousemoved) {
					// Re-render its old location
					m_client->m_oldmousepos = m_client->m_oldmousepos.intersect(m_client->m_ScaledScreen); // sf@2002
					if (!m_client->m_oldmousepos.is_empty())
						update.add_changed(m_client->m_oldmousepos);

					// And render its new one
					m_client->m_encodemgr.m_buffer->GetMousePos(m_client->m_oldmousepos);
					m_client->m_oldmousepos = m_client->m_oldmousepos.intersect(m_client->m_ScaledScreen);
					if (!m_client->m_oldmousepos.is_empty())
						update.add_changed(m_client->m_oldmousepos);
					m_client->m_mousemoved = FALSE;
				}
			}

			// SEND THE CLIPBOARD
			// If there is clipboard text to be sent then send it
			// Also allow in loopbackmode
			// Loopback mode with VNC Viewer will cause a loping
			// But ssh is back working
			{
				bool bShouldFlush = false;
				std::lock_guard l(m_client->GetUpdateLock());
				// adzm - 2010-07 - Extended clipboard
				// send any clipboard data that should be sent automatically
				if (m_client->m_clipboard.m_bNeedToProvide) {
					m_client->m_clipboard.m_bNeedToProvide = false;
					if (m_client->m_clipboard.settings.m_bSupportsEx) {
						int actualLen = m_client->m_clipboard.extendedClipboardDataMessage.GetDataLength();

						rfbServerCutTextMsg message;
						memset(&message, 0, sizeof(rfbServerCutTextMsg));
						message.type = rfbServerCutText;

						message.length = Swap32IfLE(-actualLen);

						bShouldFlush = true;

						//adzm 2010-09 - minimize packets. SendExact flushes the queue.
						if (!m_client->SendRFBMsgQueue(rfbServerCutText,
							(BYTE*)&message, sizeof(message))) {
							m_client->m_socket->Close();
						}
						if (!m_client->m_socket->SendExactQueue((char*)(m_client->m_clipboard.extendedClipboardDataMessage.GetData()), m_client->m_clipboard.extendedClipboardDataMessage.GetDataLength()))
							m_client->m_socket->Close();
					}
					else {
						rfbServerCutTextMsg message;
						memset(&message, 0, sizeof(rfbServerCutTextMsg));

						// Convert wstring to ANSI for wire transmission
						const wchar_t* cliptext_w = m_client->m_clipboard.m_strLastCutText.c_str();
						int ansiLen = WideCharToMultiByte(CP_ACP, 0, cliptext_w, -1, NULL, 0, NULL, NULL);
						char* cliptext = new char[ansiLen];
						WideCharToMultiByte(CP_ACP, 0, cliptext_w, -1, cliptext, ansiLen, NULL, NULL);

						char* unixtext = new char[ansiLen];

						// Replace CR-LF with LF - never send CR-LF on the wire,
						// since Unix won't like it
						int unixpos = 0;
						size_t cliplen = strlen(cliptext);
						for (unsigned int x = 0; x < cliplen; x++) {
							if (cliptext[x] != '\x0d') {
								unixtext[unixpos] = cliptext[x];
								unixpos++;
							}
						}
						unixtext[unixpos] = 0;
						delete[] cliptext;

						message.length = Swap32IfLE(strlen(unixtext));

						bShouldFlush = true;

						//adzm 2010-09 - minimize packets. SendExact flushes the queue.
						if (!m_client->SendRFBMsgQueue(rfbServerCutText,
							(BYTE*)&message, sizeof(message))) {
							m_client->m_socket->Close();
						}
						if (!m_client->m_socket->SendExactQueue(unixtext, (const VCard)strlen(unixtext)))
							m_client->m_socket->Close();
						delete[] unixtext;
					}
					m_client->m_clipboard.extendedClipboardDataMessage.Reset();
				}

				// adzm - 2010-07 - Extended clipboard
				// notify of any other formats
				if (m_client->m_clipboard.m_bNeedToNotify) {
					m_client->m_clipboard.m_bNeedToNotify = false;
					if (m_client->m_clipboard.settings.m_bSupportsEx) {
						int actualLen = m_client->m_clipboard.extendedClipboardDataNotifyMessage.GetDataLength();

						rfbServerCutTextMsg message;
						memset(&message, 0, sizeof(rfbServerCutTextMsg));
						message.type = rfbServerCutText;

						message.length = Swap32IfLE(-actualLen);

						//adzm 2010-09 - minimize packets. SendExact flushes the queue.Queue

						bShouldFlush = true;

						if (!m_client->SendRFBMsgQueue(rfbServerCutText,
							(BYTE*)&message, sizeof(message))) {
							m_client->m_socket->Close();
						}
						if (!m_client->m_socket->SendExact((char*)(m_client->m_clipboard.extendedClipboardDataNotifyMessage.GetData()), m_client->m_clipboard.extendedClipboardDataNotifyMessage.GetDataLength()))
							m_client->m_socket->Close();
					}
					m_client->m_clipboard.extendedClipboardDataNotifyMessage.Reset();
				}

				if (bShouldFlush)
					m_client->m_socket->ClearQueue();
			}

			// SEND AN UPDATE

			// Update the client palette if necessary

			if (send_palette)
				m_client->SendPalette();

			//add extra check to avoid buffer/encoder sync problems
			if ((m_client->m_encodemgr.m_scrinfo.framebufferHeight == m_client->m_encodemgr.m_buffer->m_scrinfo.framebufferHeight) &&
				(m_client->m_encodemgr.m_scrinfo.framebufferWidth == m_client->m_encodemgr.m_buffer->m_scrinfo.framebufferWidth) &&
				(m_client->m_encodemgr.m_scrinfo.format.bitsPerPixel == m_client->m_encodemgr.m_buffer->m_scrinfo.format.bitsPerPixel &&
					m_client->initialCapture_done)) {
				if (settings->getMaxCpu() == 100)
					m_client->sendingUpdate = true;
				if (m_client->SendUpdate(update)) {
					clipregion.clear();
/*#ifdef _DEBUG
					static DWORD sNotifyLastCopy1 = GetTickCount();
					DWORD now = GetTickCount();;
					OutputDevMessage("==================== SendUpdate %4d =======================", now - sNotifyLastCopy1);
					sNotifyLastCopy1 = now;
#endif*/
				}
				m_client->sendingUpdate = false;
			}
			else
				m_client->m_incr_rgn.assign_union(clipregion);
		}
		std::this_thread::yield();
	}
}

vncClientThread::~vncClientThread()
{
	if (m_client != NULL && !m_deleted)
		delete m_client;
	if (point_status) delete[] point_status;
}

BOOL
vncClientThread::Init(vncClient* client, vncServer* server, VSocket* socket, BOOL auth, BOOL shared)
{
	// Save the server pointer and window handle
	m_deleted = false;
	m_server = server;
	m_socket = socket;
	m_client = client;
	m_auth = auth;
	m_shared = shared;
	m_autoreconnectcounter_quit = false;
	m_client->m_Autoreconnect = m_server->AutoReconnect();
	m_server->AutoReconnect(false);

	m_AutoReconnectPort = m_server->AutoReconnectPort();
	strcpy_s(m_szAutoReconnectAdr, m_server->AutoReconnectAdr());
	strcpy_s(m_szAutoReconnectId, m_server->AutoReconnectId());
	point_status = NULL;
	nr_points = 0;
	std::thread thread;
	try {
		thread = std::thread([this] {
			run();
			delete this;
		});
	}
	catch (const std::system_error& e) {
		vnclog.Print(LL_INTERR, VNCLOG("failed to start client thread: %s\n"), e.what());
		m_client = NULL;
		return FALSE;
	}
	thread.detach();
	return TRUE;
}

BOOL
vncClientThread::InitVersion()
{
	bool repeaterkeepaliveloop = true;
	rfbProtocolVersionMsg protocol_ver{};
	while (repeaterkeepaliveloop)
	{
		// adzm 2010-09
		repeaterkeepaliveloop = false;
		m_major = 0;
		m_minor = 0;

		protocol_ver[12] = 0;
		if (strcmp(m_client->ProtocolVersionMsg, "0.0.0.0") == 0)
		{
			// Generate the server's protocol version
			// RDV 2010-6-10
			rfbProtocolVersionMsg protocolMsg{};
			sprintf_s((char*)protocolMsg, 13,
				rfbProtocolVersionFormat,
				rfbProtocolMajorVersion,
				rfbProtocolMinorVersion);
			// adzm 2010-08
			bool bRetry = true;
			bool bReady = false;
			int nRetry = 0;
			while (!bReady && bRetry) {
				// RDV 2010-6-10
				int Send_OK = 0;
				int Recv_OK = 0;
				Send_OK = m_socket->SendExact((char*)&protocolMsg, sz_rfbProtocolVersionMsg);
				if (Send_OK == 1)
				{
					Recv_OK = m_socket->ReadExact((char*)&protocol_ver, sz_rfbProtocolVersionMsg);
				}
				// Send our protocol version, and get the client's protocol version
				if (!Send_OK || !Recv_OK) {
					bReady = false;
					// we need to reconnect!

					Sleep(std::min(nRetry * 1000, 30000));

					if (TryReconnect()) {
						// reconnect if in SC mode and not already using AutoReconnect
						bRetry = true;
						nRetry++;
					}
					else {
						bRetry = false;
					}
				}
				else {
					bReady = true;
				}
			}

			if (!bReady) {
				return FALSE;
			}
		}
		else memcpy(protocol_ver, m_client->ProtocolVersionMsg, sz_rfbProtocolVersionMsg);
		//We let the repeater send a invalid sz_rfbProtocolVersionMsg, that start with "REP"
		//Old serverversion return FALSE; and close repeater connection
		//Using an old repeater this doesn't make a difference

		if (strncmp(protocol_ver, "REP", 3) == 0)
		{
			vnclog.Print(LL_STATE, VNCLOG("Keepalive received\n"));
			repeaterkeepaliveloop = true;
		}
	}

	// sf@2006 - Trying to fix neverending authentication bug - Check if this is RFB protocol
	if (strncmp(protocol_ver, "RFB", 3) != 0)
		return FALSE;

	// Check viewer's the protocol version
	sscanf_s((char*)&protocol_ver, rfbProtocolVersionFormat, &m_major, &m_minor);
	if (m_major != rfbProtocolMajorVersion)
		return FALSE;

	return TRUE;
}

BOOL
vncClientThread::InitGiiVersion()
{
	BOOL bReady = FALSE;
	if (true)
	{
		// Generate the server's Gii protocol version
		rfbGIIServerVersionMsg rfbGIIServerVersion{};
		rfbGIIServerVersion.header.messageType = rfbGIIMessage;
		rfbGIIServerVersion.header.subType = rfbGIIVersionMessage; //big endian
		//rfbGIIServerVersion.header.subType = 1;
		rfbGIIServerVersion.header.length = 4;
		rfbGIIServerVersion.header.length = Swap16IfLE(rfbGIIServerVersion.header.length);
		rfbGIIServerVersion.maxVersion = rfbGIIMaxVersion;
		rfbGIIServerVersion.maxVersion = Swap16IfLE(rfbGIIServerVersion.maxVersion);
		rfbGIIServerVersion.minVersion = rfbGIIMinVersion;
		rfbGIIServerVersion.minVersion = Swap16IfLE(rfbGIIServerVersion.minVersion);
		// Send our protocol version, and get the client's protocol version
		if (!m_socket->SendExactQueue((char*)&rfbGIIServerVersion, sz_rfbGIIServerVersionMsg))
		{
			vnclog.Print(LL_INTINFO, VNCLOG("Write GII Protocol Version failed"));
			bReady = FALSE;
		}
		else
		{
			vnclog.Print(LL_INTINFO, VNCLOG("Write GII Protocol Version"));
			bReady = TRUE;
		}
	}
	else
	{
		vnclog.Print(LL_INTINFO, VNCLOG("Touch Support Disabled -> DOESN'T Write GII Protocol Version"));
	}
	return bReady;
}

// RDV 2010-4-10
// Ask user Permission Accept/Reject
// Interactive, destop depended
BOOL
vncClientThread::FilterClients_Ask_Permission()
{
	// Verify the peer host name against the AuthHosts string
	vncServer::AcceptQueryReject verified;
	if (m_auth) {
		verified = vncServer::aqrAccept;
	}
	else {
		verified = m_server->VerifyHost(m_socket->GetPeerName(false));
	}

	// If necessary, query the connection with a timed dialog
	char username[UNLEN + 1];
	if (!processHelper::CurrentUser(username, sizeof(username))) return false;
	if ((strcmp(username, "") != 0) || settings->getQueryIfNoLogon()) // marscha@2006 - Is AcceptDialog required even if no user is logged on
	{
		if (verified == vncServer::aqrQuery) {
			// 10 Dec 2008 jdp reject/accept all incoming connections if the workstation is locked
			if (processHelper::IsWSLocked() && !settings->getQueryIfNoLogon()) {
				if (m_server->QueryAcceptLocked())
					verified = m_server->QueryAccept() == 1 ? vncServer::aqrAccept : vncServer::aqrReject;
				else
					//m_queryaccept==2, new method to allow accept on locked user
					verified = vncServer::aqrAccept;
			}
			else {
				vncAcceptDialog* acceptDlg = new vncAcceptDialog(settings->getQueryTimeout(), m_server->QueryAccept() == 1, m_socket->GetPeerName(true), m_client->infoMsg, settings->getNotification(), m_client->infoMsgIsUtf8);
				if (acceptDlg == NULL) {
					if (m_server->QueryAccept() == 1)
						verified = vncServer::aqrAccept;
					else
						verified = vncServer::aqrReject;
				}
				else if (!(acceptDlg->DoDialog()))
					verified = vncServer::aqrReject;
			}
		}
	}

	if (verified == vncServer::aqrReject) {
		return FALSE;
	}
	return TRUE;
}

// RDV 2010-4-10
// Filter Blacklisted are refused connection
// Not interactive, not destop depended
BOOL
vncClientThread::FilterClients_Blacklist()
{
	// Verify the peer host name against the AuthHosts string
	vncServer::AcceptQueryReject verified;
	if (m_auth) {
		verified = vncServer::aqrAccept;
	}
	else {
		verified = m_server->VerifyHost(m_socket->GetPeerName(false));
	}

	if (verified == vncServer::aqrReject) {
		return FALSE;
	}
	return TRUE;
}

BOOL vncClientThread::CheckEmptyPasswd()
{
	vncPasswd::ToText plain(settings->getPasswd(), settings->getSecure());
	if ((strlen(plain) == 0) && settings->getAuthRequired())
	{
		vnclog.Print(LL_CONNERR, VNCLOG("no password specified for server - client rejected\n"));
		SendConnFailed("This server does not have a valid password enabled."
			"Until a password is set, incoming connections cannot be accepted.");
		return FALSE;
	}
	return TRUE;
}

BOOL
vncClientThread::CheckLoopBack()
{
	if (!settings->getAllowLoopback())
	{
		char* localname = _strdup(m_socket->GetSockName());
		char* remotename = _strdup(m_socket->GetPeerName(false));

		// Check that the local & remote names are different!
		if ((localname != NULL) && (remotename != NULL))
		{
			BOOL ok = _stricmp(localname, remotename) != 0;

			if (localname != NULL)
				free(localname);

			if (remotename != NULL)
				free(remotename);

			if (!ok)
			{
				SendConnFailed("Local loop-back connections are disabled.");
				return FALSE;
			}
		}
	}
	else
	{
		char* localname = _strdup(m_socket->GetSockName());
		char* remotename = _strdup(m_socket->GetPeerName(false));

		// Check that the local & remote names are different!
		if ((localname != NULL) && (remotename != NULL))
		{
			BOOL ok = _stricmp(localname, remotename) != 0;

			if (localname != NULL)
				free(localname);

			if (remotename != NULL)
				free(remotename);

			if (!ok)
			{
				m_client->m_IsLoopback = true;
			}
		}
	}
	return TRUE;
}

//WARNING  USING THIS FUNCTION AT A WRONG PLACE
//SEND  0 ---> rfbVncAuthOK
void vncClientThread::SendConnFailed(const char* szMessage)
{
	//adzm 2010-09 - minimize packets. SendExact flushes the queue.
	if (m_minor >= 7)
	{
		// 0 = Failure
		CARD8 value = 0;
		if (!m_socket->SendExactQueue((char*)&value, sizeof(value)))
			return;
	}
	else
	{
		CARD32 auth_val = Swap32IfLE(rfbConnFailed);
		if (!m_socket->SendExactQueue((char*)&auth_val, sizeof(auth_val)))
			return;
	}
	CARD32 errlen = Swap32IfLE(strlen(szMessage));
	if (!m_socket->SendExactQueue((char*)&errlen, sizeof(errlen)))
		return;
	m_socket->SendExact(szMessage, (const VCard)strlen(szMessage));
}

void vncClientThread::LogAuthResult(bool success)
{
	if (!success)
		vnclog.Print(LL_CONNERR, VNCLOG("authentication failed\n"));
}

BOOL
vncClientThread::InitAuthenticate()
{
	vnclog.Print(LL_INTINFO, "Entered InitAuthenticate\n");
	// RDV 2010-4-10
	// Split Filter in desktop in/depended
	if (!FilterClients_Blacklist())
	{
		vnclog.Print(LL_LOGSCREEN, "Blacklisten: connection has been rejected");
		SendConnFailed("Your connection has been rejected to many attempts.");
		return FALSE;
	}
	if (!CheckEmptyPasswd()) return FALSE;
	if (!CheckLoopBack()) return FALSE;

	// Refuse new connections before authentication when the server is full.
	// At this point SendConnFailed still produces a valid protocol message
	// (zero security types for RFB >= 3.8, rfbConnFailed for older viewers),
	// so the viewer displays the reason instead of misparsing the next
	// handshake bytes as a ServerInit message.
	if (m_server->getNumberViewers() > settings->getMaxViewers() - 1
		&& settings->getMaxViewerSetting() == 0)
	{
		SendConnFailed("Max viewers reached");
		return FALSE;
	}

	//adzm 2010-09 - Do the actual authentication
	if (m_minor >= 7) {
		std::vector<CARD8> current_auth;
		if (!AuthenticateClient(current_auth)) {
			return FALSE;
		}
	}
	else {
		// RDV 2010-4-10
		if (!FilterClients_Ask_Permission())
		{
			SendConnFailed("Your connection has been rejected.");
			return FALSE;
		}
		if (!AuthenticateLegacyClient()) {
			return FALSE;
		}
	}

	if (m_server->getNumberViewers() > settings->getMaxViewers() - 1
		&& settings->getMaxViewerSetting() != 0)
	{
		m_server->AddAuthHostsBlacklist(m_client->GetClientNameAddress());
		m_server->AddAuthHostsBlacklist(m_client->GetClientNameAddress());
		m_server->AddAuthHostsBlacklist(m_client->GetClientNameAddress());
		m_server->AddAuthHostsBlacklist(m_client->GetClientNameAddress());
		m_server->AddAuthHostsBlacklist(m_client->GetClientNameAddress());
		m_server->AddAuthHostsBlacklist(m_client->GetClientNameAddress());

		m_server->GetClient(m_server->getOldestViewer())->Kill();
		m_client->forceBlacklist = true;
	}

	// Read the client's initialisation message
	rfbClientInitMsg client_ini{};
	if (!m_socket->ReadExact((char*)&client_ini, sz_rfbClientInitMsg))
		return FALSE;

	if (client_ini.flags & clientInitExtraMsgSupport) {
		rfbClientInitExtraMsg msg{};
		if (!m_socket->ReadExact((char*)&msg, sz_rfbClientInitExtraMsg))
			return FALSE;
		if (msg.textLength < 0 || msg.textLength > 254)
			return FALSE;
		
		if (client_ini.flags & clientInitExtraMsgUnicode) {
			// Client sends UTF-16LE Unicode directly
			wchar_t infoMsgW[128];
			if (!m_socket->ReadExact((char*)infoMsgW, msg.textLength))
				return FALSE;
			infoMsgW[msg.textLength / sizeof(wchar_t)] = L'\0';
			// Convert to UTF-8 for storage in m_client->infoMsg
			WideCharToMultiByte(CP_UTF8, 0, infoMsgW, -1, m_client->infoMsg, 255, NULL, NULL);
			m_client->infoMsgIsUtf8 = true;
		} else {
			// Legacy: client sends UTF-8 (or CP_ACP for very old clients)
			if (!m_socket->ReadExact(m_client->infoMsg, msg.textLength))
				return FALSE;
			m_client->infoMsg[msg.textLength] = '\0';
			// Auto-detect UTF-8 vs. CP_ACP so the new server displays both correctly.
			if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, m_client->infoMsg, -1, NULL, 0) > 0)
				m_client->infoMsgIsUtf8 = true;
			else
				m_client->infoMsgIsUtf8 = false;
		}
	}

	// Check the FilterClients thing after final auth
	if ((m_minor >= 7) && !FilterClients_Ask_Permission())
	{
		vnclog.Print(LL_CLIENTS, VNCLOG("Your connection has been rejected.\n"));
		return FALSE;
	}

	// If the client wishes to have exclusive access then remove other clients
	if (settings->getConnectPriority() == 3 && !m_shared)
	{
		// Existing
		if (m_server->AuthClientCount() > 0)
		{
			vnclog.Print(LL_CLIENTS, VNCLOG("connections already exist - client rejected\n"));
			return FALSE;
		}
	}
	// adzm 2010-09
	if (!(client_ini.flags & clientInitShared) && !m_shared)
	{
		// Which client takes priority, existing or incoming?
		if (settings->getConnectPriority() < 1)
		{
			// Incoming
			vnclog.Print(LL_INTINFO, VNCLOG("non-shared connection - disconnecting old clients\n"));
			m_server->KillAuthClients();
		}
		else if (settings->getConnectPriority() > 1)
		{
			// Existing
			if (m_server->AuthClientCount() > 0)
			{
				vnclog.Print(LL_CLIENTS, VNCLOG("connections already exist - client rejected\n"));
				return FALSE;
			}
		}
	}

	// Tell the server that this client is ok
	return m_server->Authenticated(m_client->GetClientId());
}

BOOL vncClientThread::AuthenticateClient(std::vector<CARD8>& current_auth)
{
	// adzm 2010-09 - Gather all authentication types we support
	std::vector<CARD8> auth_types;

	// obviously needs to be one that we suggested in the first place
	bool bSCPromptActive = std::find(current_auth.begin(), current_auth.end(), rfbUltraVNC_SCPrompt) != current_auth.end();

	if (current_auth.empty()) {
		// send the UltraVNC auth type to identify ourselves as an UltraVNC Server, but only initially
		auth_types.push_back(rfbUltraVNC);
		auth_types.push_back(rfbClientInitExtraMsgSupportNew);
	}	

	if ((settings->getScPrompt() || settings->getScExit()) && !bSCPromptActive)
	{
		// adzm 2010-10 - Add the SCPrompt pseudo-auth
		auth_types.push_back(rfbUltraVNC_SCPrompt);
	}
	else
	{
		vncPasswd::ToText plain(settings->getPasswd(), settings->getSecure());

		if (m_auth || (strlen(plain) == 0))
		{
			auth_types.push_back(rfbNoAuth);
		}
		else {
			auth_types.push_back(rfbVncAuth);
		}
	}

	// adzm 2010-09 - Send the auths
	{
		CARD8 authCount = (CARD8)auth_types.size();
		if (!m_socket->SendExactQueue((const char*)&authCount, sizeof(authCount)))
			return FALSE;

		for (std::vector<CARD8>::iterator auth_it = auth_types.begin(); auth_it != auth_types.end(); auth_it++)
		{
			CARD8 authType = *auth_it;
			if (!m_socket->SendExactQueue((const char*)&authType, sizeof(authType)))
				return FALSE;
		}
		if (!m_socket->ClearQueue())
			return FALSE;
	}
	// read the accepted auth type
	CARD8 auth_accepted = rfbInvalidAuth;
	std::string auth_message;
	if (!m_socket->ReadExact((char*)&auth_accepted, sizeof(auth_accepted)))
		return FALSE;

	// obviously needs to be one that we suggested in the first place
	vnclog.Print(LL_INTINFO, "Client selected auth type: %d\n", (int)auth_accepted);

	if (std::find(auth_types.begin(), auth_types.end(), auth_accepted) == auth_types.end()) {
		return FALSE;
	}

	// Authenticate the connection, if required
	BOOL auth_success = FALSE;
	switch (auth_accepted)
	{
	case rfbUltraVNC:
		vnclog.Print(LL_LOGSCREEN, "UltraVNC Viewer");
		auth_success = true;
		break;
	case rfbVncAuth:
		auth_success = AuthVnc(auth_message);
		vnclog.Print(LL_LOGSCREEN, "Vnc password success = %d", auth_success);
		break;
	case rfbNoAuth:
		auth_success = TRUE;
		break;
	case rfbUltraVNC_SCPrompt:
		// adzm 2010-10 - Do the SCPrompt auth
		auth_success = AuthSCPrompt(auth_message);
		break;
	default:
		auth_success = FALSE;
		break;
	}
	LogAuthResult(auth_success ? true : false);

	// Return the result
	CARD32 auth_result = rfbVncAuthFailed;
	if (auth_success == 1) {
		current_auth.push_back(auth_accepted);

		if (auth_accepted == rfbUltraVNC) {
			auth_result = rfbVncAuthContinue;
		}
		else if ((settings->getScPrompt() || settings->getScExit()) && !bSCPromptActive) {
			auth_result = rfbVncAuthContinue;
		}
		else {
			auth_result = rfbVncAuthOK;
		}
	}

	// RDV 2010-4-10
	// This is a good spot for asking the user permission Accept/Reject
	// Only when auth_result == rfbVncAuthOK, in all other cases it isn't needed
	// adzm 2010-10 - This was causing failure with DSM plugin, since this is
	// pretty much the same as another auth type we'll just move it into that code
	// instead. So see the AuthSCPrompt function.

	// RFB 3.7 proceeds directly to initialization after security type None.
	if (m_minor != 7 || auth_accepted != rfbNoAuth) {
		CARD32 auth_result_msg = Swap32IfLE(auth_result);
		if (!m_socket->SendExactQueue((char*)&auth_result_msg, sizeof(auth_result_msg)))
			return FALSE;
	}

	// Send a failure reason
	if (!auth_success) {
		if (auth_message.empty()) {
			vnclog.Print(LL_LOGSCREEN, "Authentication failed");
			auth_message = "authentication rejected";
		}
		CARD32 auth_message_length = Swap32IfLE(auth_message.length());
		if (!m_socket->SendExactQueue((char*)&auth_message_length, sizeof(auth_message_length)))
			return FALSE;
		if (!m_socket->SendExact(auth_message.c_str(), (const VCard)auth_message.length()))
			return FALSE;
		return FALSE;
	}

	if (!m_socket->ClearQueue())
		return FALSE;

	if (auth_success && auth_result == rfbVncAuthContinue) {
		if (!AuthenticateClient(current_auth)) {
			return FALSE;
		}
	}

	if (auth_success) {
		return TRUE;
	}
	else {
		return FALSE;
	}
}

BOOL vncClientThread::AuthenticateLegacyClient()
{
	vncPasswd::ToText plain(settings->getPasswd(), settings->getSecure());

	CARD32 auth_type = rfbInvalidAuth;

	if (strlen(plain) > 0)
	{
		auth_type = rfbVncAuth;
	}
	else if (m_auth || (strlen(plain) == 0))
	{
		auth_type = rfbNoAuth;
	}

	// abort if invalid
	if (auth_type == rfbInvalidAuth) {
		SendConnFailed("unable to determine legacy authentication method");
		return FALSE;
	}

	// RDV 2010-4-10
	// CARD32, byte swap is needed
	auth_type = Swap32IfLE(auth_type);
	// adzm 2010-09 - Send the single auth type
	if (!m_socket->SendExact((const char*)&auth_type, sizeof(auth_type)))
		return FALSE;
	// RDV 2010-4-10
	// CARD32, reset original
	auth_type = Swap32IfLE(auth_type);

	// Authenticate the connection, if required
	BOOL auth_success = FALSE;

	std::string auth_message;
	switch (auth_type)
	{
	case rfbVncAuth:
		auth_success = AuthVnc(auth_message);
		break;
	case rfbNoAuth:
		auth_success = TRUE;
		break;
	default:
		auth_success = FALSE;
		break;
	}

	LogAuthResult(auth_success ? true : false);

	// Return the result
	CARD32 auth_result = rfbVncAuthFailed;
	if (auth_success) {
		auth_result = rfbVncAuthOK;
	}
	//proto 6.2.1 np securityresult for none 3.3 and 3.7
	if (auth_type != rfbNoAuth)
	{
		CARD32 auth_result_msg = Swap32IfLE(auth_result);
		if (!m_socket->SendExact((char*)&auth_result_msg, sizeof(auth_result_msg)))
			return FALSE;
	}

	if (auth_success) {
		return TRUE;
	}
	else {
		return FALSE;
	}
}

BOOL vncClientThread::AuthVnc(std::string& auth_message)
{
	vncPasswd::ToText plain(settings->getPasswd(), settings->getSecure());

	BOOL auth_ok = FALSE;
	{
		// Now create a 16-byte challenge
		char challenge[16]{};
		char challenge2[16]; //PGM
		char response[16];
		vncRandomBytes((BYTE*)&challenge);
		memcpy(challenge2, challenge, 16); //PGM

		{
			vnclog.Print(LL_INTINFO, "password authentication\n");
			if (!m_socket->SendExact(challenge, sizeof(challenge)))
			{
				vnclog.Print(LL_SOCKERR, VNCLOG("Failed to send challenge to client\n"));
				return FALSE;
			}

			// Give the user time to type the password (raise timeout for interactive wait)
			m_socket->SetTimeout(120000);
			m_client->authAttempted = true;
			// Read the response
			if (!m_socket->ReadExact(response, sizeof(response)))
			{
				vnclog.Print(LL_SOCKERR, VNCLOG("Failed to receive challenge response from client\n"));
				return FALSE;
			}
			// Restore handshake timeout after the interactive wait
			m_socket->SetTimeout(30000);
			// Encrypt the challenge bytes
			vncEncryptBytes((BYTE*)&challenge, plain);

			auth_ok = TRUE;
			// Compare them to the response
			for (int i = 0; i < sizeof(challenge); i++)
			{
				if (challenge[i] != response[i])
				{
					auth_ok = FALSE;
					break;
				}
			}
			if (!auth_ok) //PGM
			{ //PGM
				vncPasswd::ToText plain2(settings->getPasswdViewOnly(), settings->getSecure()); //PGM
				if ((strlen(plain2) > 0)) //PGM
				{ //PGM
					vnclog.Print(LL_INTINFO, "View-only password authentication\n"); //PGM
					m_client->EnableKeyboard(false); //PGM
					m_client->EnablePointer(false); //PGM
					m_client->EnableGii(false);
					auth_ok = TRUE; //PGM

					// Encrypt the view-only challenge bytes //PGM
					vncEncryptBytes((BYTE*)&challenge2, plain2); //PGM

					// Compare them to the response //PGM
					for (int i = 0; i < sizeof(challenge2); i++) //PGM
					{ //PGM
						if (challenge2[i] != response[i]) //PGM
						{ //PGM
							auth_ok = FALSE; //PGM
							break; //PGM
						} //PGM
					} //PGM
				} //PGM
			} //PGM
		}
	}

	if (auth_ok) {
		return TRUE;
	}
	else {
		return FALSE;
	}
}

// adzm 2010-10
BOOL vncClientThread::AuthSCPrompt(std::string& auth_message)
{
	// Check if viewer accept connection
	char mytext[1024];
	getinfo(mytext);
	int size = (int)strlen(mytext);
	//adzm 2010-09 - minimize packets. SendExact flushes the queue.
	if (!m_socket->SendExactQueue((char*)&size, sizeof(int)))
		return FALSE;
	if (!m_socket->SendExact((char*)mytext, size))
		return FALSE;
	// Give the user time to respond to the SC prompt (raise timeout for interactive wait)
	m_socket->SetTimeout(120000);
	m_client->authAttempted = true;
	int nummer = 0;
	if (!m_socket->ReadExact((char*)&nummer, sizeof(int)))
	{
		m_socket->SetTimeout(30000);
		return FALSE;
	}
	m_socket->SetTimeout(30000);
	if (nummer == 0)
	{
		auth_message = "Viewer refused connection";
		return FALSE;
	}
	else {
		return TRUE;
	}
}

void
ClearKeyState(BYTE key)
{
	// This routine is used by the VNC client handler to clear the
	// CAPSLOCK, NUMLOCK and SCROLL-LOCK states.

	BYTE keyState[256]{};

	GetKeyboardState((LPBYTE)&keyState);

	if (keyState[key] & 1)
	{
		// Simulate the key being pressed
		keybd_event(key, 0, KEYEVENTF_EXTENDEDKEY, 0);

		// Simulate it being release
		keybd_event(key, 0, KEYEVENTF_EXTENDEDKEY | KEYEVENTF_KEYUP, 0);
	}
}

// Modif sf@2002
// Get the local ip addresses as a human-readable string.
// If more than one, then with \n between them.
// If not available, then gets a message to that effect.
void GetIPString(char* buffer, int buflen)
{
	char namebuf[256];

	if (gethostname(namebuf, 256) != 0)
	{
		strncpy_s(buffer, buflen, "Host name unavailable", buflen);
		return;
	}
	if (settings->getIPV6()) {
		*buffer = '\0';

		LPSOCKADDR sockaddr_ip;
		struct addrinfo hint;
		struct addrinfo* serverinfo = 0;
		memset(&hint, 0, sizeof(hint));
		hint.ai_family = AF_UNSPEC;
		hint.ai_socktype = SOCK_STREAM;
		hint.ai_protocol = IPPROTO_TCP;
		struct sockaddr_in6* pIpv6Addr;
		struct sockaddr_in6 Ipv6Addr;
		memset(&Ipv6Addr, 0, sizeof(Ipv6Addr));

		//make sure the buffer is not overwritten

		if (getaddrinfo(namebuf, 0, &hint, &serverinfo) == 0)
		{
			struct addrinfo* p;
			p = serverinfo;
			for (p = serverinfo; p != NULL; p = p->ai_next) {
				switch (p->ai_family) {
				case AF_INET:
				{
					break;
				}
				case AF_INET6:
				{
					char ipstringbuffer[46];
					DWORD ipbufferlength = 46;
					ipbufferlength = 46;
					memset(ipstringbuffer, 0, 46);

					pIpv6Addr = (struct sockaddr_in6*)p->ai_addr;
					memcpy(&Ipv6Addr, pIpv6Addr, sizeof(Ipv6Addr));
					Ipv6Addr.sin6_family = AF_INET6;

					sockaddr_ip = (LPSOCKADDR)p->ai_addr;

					WSAAddressToString(sockaddr_ip, (DWORD)p->ai_addrlen, NULL, ipstringbuffer, &ipbufferlength);
					char			szText[256];
					memset(szText, 0, 256);
					strncpy_s(szText, ipstringbuffer, ipbufferlength - 4);
					strcat_s(szText, "-");
					int len = strlen(buffer);
					int len2 = strlen(szText);
					if (len + len2 < buflen)strcat_s(buffer, buflen, szText);
					break;
				}
				default:
					break;
				}
			}

		}
		freeaddrinfo(serverinfo);
	}
	else {
		HOSTENT* ph = NULL;
		ph = gethostbyname(namebuf);
		if (!ph)
		{
			strncpy_s(buffer, buflen, "IP address unavailable", buflen);
			return;
		}

		*buffer = '\0';
		char digtxt[5];
		for (int i = 0; ph->h_addr_list[i]; i++)
		{
			for (int j = 0; j < ph->h_length; j++)
			{
				sprintf_s(digtxt, "%d.", (unsigned char)ph->h_addr_list[i][j]);
				strncat_s(buffer, buflen, digtxt, (buflen - 1) - strlen(buffer));
			}
			buffer[strlen(buffer) - 1] = '\0';
			if (ph->h_addr_list[i + 1] != 0)
				strncat_s(buffer, buflen, ", ", (buflen - 1) - strlen(buffer));
		}
	}
}

// adzm 2010-08
bool vncClientThread::InitSocket()
{
	// To avoid people connecting and then halting the connection, set a timeout

	// adzm 2010-10 - Set 0 timeout if using repeater
	VBool bSocketTimeoutSet = VFalse;
	if (m_client->GetRepeaterID()) {
		bSocketTimeoutSet = m_socket->SetTimeout(0);
	}
	else {
		bSocketTimeoutSet = m_socket->SetTimeout(30000);
	}
	if (!bSocketTimeoutSet) {
		vnclog.Print(LL_INTERR, VNCLOG("failed to set socket timeout(%d)\n"), GetLastError());
	}

	// Detect loopback early so auth relaxation decisions can be applied before
	// any protocol handshaking. The peer address comes from the OS, so it cannot be
	// spoofed by a remote client. Always recompute (not just set-to-true): the same
	// vncClient/socket pair can be reused across a repeater/auto-reconnect cycle
	// (see TryReconnect(), which calls InitSocket() again on a new outbound socket),
	// so a stale loopback flag from a previous connection must not leak forward.
	const char* peerAddr = m_socket->GetPeerName(false);
	m_client->m_IsLoopback = (peerAddr != NULL && IsLoopbackAddress(peerAddr));

	return true;
}

bool vncClientThread::TryReconnect()
{
	if (m_client == NULL) return false;
	if (fShutdownOrdered || m_client->m_Autoreconnect || !m_client->GetHost() || !m_client->GetRepeaterID()) {
		return false;
	}

	if (m_socket) {
		m_socket->Close();
		if (m_client && m_client->m_socket) {
			m_client->m_socket = NULL;
		}
		delete m_socket;
		m_socket = NULL;
	}

	// Attempt to create a new socket
	VSocket* tmpsock = new VSocket;
	if (!tmpsock) {
		return false;
	}

	m_socket = tmpsock;
	if (m_client) {
		m_client->m_socket = tmpsock;
	}

	// Connect out to the specified host on the UltraVNC Viewer listen port
	// To be really good, we should allow a display number here but
	// for now we'll just assume we're connecting to display zero
	bool result;
	if (settings->getIPV6())
		result = m_socket->CreateConnect(m_client->GetHost(), m_client->GetHostPort());
	else {
		m_socket->Create();
		result = m_socket->Connect(m_client->GetHost(), m_client->GetHostPort());
	}
	if (result) {
		if (m_client->GetRepeaterID()) {
			char finalidcode[_MAX_PATH];
			//adzm 2010-08 - this was sending uninitialized data over the wire
			ZeroMemory(finalidcode, sizeof(finalidcode));
			strncpy_s(finalidcode, m_client->GetRepeaterID(), sizeof(finalidcode) - 1);

			m_socket->Send(finalidcode, 250);

			InitSocket();

			return true;
		}
	}

	return false;
}

void
vncClientThread::run()
{
	InjectTouchInputUVNC = NULL;
	InitializeTouchInjectionUVNC = NULL;
	HINSTANCE user32 = LoadLibraryExA("user32.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
	if (user32) {
		InjectTouchInputUVNC = (PtrInjectTouchInput)(GetProcAddress(user32, "InjectTouchInput"));
		InitializeTouchInjectionUVNC = (PtrInitializeTouchInjection)(GetProcAddress(user32, "InitializeTouchInjection"));
	}

	// All this thread does is go into a socket-receive loop,
	// waiting for stuff on the given socket

	// IMPORTANT : ALWAYS call RemoveClient on the server before quitting
	// this thread.
	SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);

	vnclog.Print(LL_CLIENTS, VNCLOG("client connected : %s (%hd)\n"),
		m_client->GetClientNameName(),
		m_client->GetClientId());
	// Save the handle to the thread's original desktop
	HDESK home_desktop = GetThreadDesktop(GetCurrentThreadId());
	HDESK input_desktop = 0;

	// Initially blacklist the client so that excess connections from it get dropped
	m_server->AddAuthHostsBlacklist(m_client->GetClientNameAddress());

	// adzm 2010-08
	if (!InitSocket()) {
		m_server->RemoveClient(m_client->GetClientId());
		return;
	}

	// GET PROTOCOL VERSION
	if (!InitVersion())
	{
		// Version negotiation failed before any auth attempt — undo pre-emptive blacklist entry.
		m_server->RemAuthHostsBlacklist(m_client->GetClientNameAddress());
		// wa@2005 - AutoReconnection attempt if required
		if (m_client->m_Autoreconnect && !fShutdownOrdered)
		{
			for (int i = 0; i < 10 * m_server->AutoReconnect_counter; i++)
			{
				Sleep(100);
				if (m_autoreconnectcounter_quit) return;
			}
			m_server->AutoReconnect_counter += 10;
			if (m_server->AutoReconnect_counter > 20) m_server->AutoReconnect_counter = 20;
			vnclog.Print(LL_INTERR, VNCLOG("PostAddNewClient I\n"));
			m_server->AutoReconnect(m_client->m_Autoreconnect);
			m_server->AutoReconnectPort(m_AutoReconnectPort);
			m_server->AutoReconnectAdr(m_szAutoReconnectAdr);
			m_server->AutoReconnectId(m_szAutoReconnectId);
			if (settings->getIPV6())
				postHelper::PostAddNewClient4(1111, 1111);
			else
				postHelper::PostAddNewClient(1111, 1111);
		}
		m_server->RemoveClient(m_client->GetClientId());
		return;
	}
	m_server->AutoReconnect_counter = 0;
	vnclog.Print(LL_INTINFO, VNCLOG("negotiated version\n"));

	// AUTHENTICATE LINK
	if (!InitAuthenticate())
	{
		// If the connection was dropped/cancelled before credentials were ever submitted,
		// undo the pre-emptive blacklist entry — no wrong password was entered.
		if (!m_client->forceBlacklist && !m_client->authAttempted)
			m_server->RemAuthHostsBlacklist(m_client->GetClientNameAddress());
		m_server->RemoveClient(m_client->GetClientId());
		if (!fShutdownOrdered) {
			if (m_client->m_Autoreconnect)
			{
				vnclog.Print(LL_INTERR, VNCLOG("PostAddNewClient II\n"));
				m_server->AutoReconnect(m_client->m_Autoreconnect);
				m_server->AutoReconnectPort(m_AutoReconnectPort);
				m_server->AutoReconnectAdr(m_szAutoReconnectAdr);
				m_server->AutoReconnectId(m_szAutoReconnectId);
				if (settings->getIPV6())
					postHelper::PostAddNewClient4(1111, 1111);
				else
					postHelper::PostAddNewClient(1111, 1111);
			}
		}
		return;
	}

	// Authenticated OK - remove from blacklist and remove timeout
	if (!m_client->forceBlacklist)
		m_server->RemAuthHostsBlacklist(m_client->GetClientNameAddress());
	m_client->forceBlacklist = false;
	m_socket->SetTimeout(settings->getIdleTimeout() * 1000);
	vnclog.Print(LL_INTINFO, VNCLOG("authenticated connection\n"));

	// Set Client Connect time
	m_client->SetConnectTime(GetTimeFunction());

	// INIT PIXEL FORMAT

	// Get the screen format
//	m_client->m_fullscreen = m_client->m_encodemgr.GetSize();

	// Modif sf@2002 - Scaling
	if (m_server->AreThereMultipleViewers() == false)
	{
		std::lock_guard l(m_client->GetUpdateLock());
		m_client->m_encodemgr.m_buffer->SetScale(settings->getDefaultScale()); // v1.1.2
	}
	else
	{
		m_client->SetScreenOffset(m_server->m_desktop->m_ScreenOffsetx, m_server->m_desktop->m_ScreenOffsety, m_server->m_desktop->SingleDisplay());
		m_client->SetBufferOffset(m_server->m_desktop->m_SWOffsetx, m_server->m_desktop->m_SWOffsety);
	}
	m_client->m_ScaledScreen = m_client->m_encodemgr.m_buffer->GetViewerSize();
	m_client->m_nScale = m_client->m_encodemgr.m_buffer->GetScale();

	// Get the name of this desktop
	// sf@2002 - v1.1.x - Complete the computer name with the IP address if necessary
	bool fIP = false;
	char desktopname[MAX_COMPUTERNAME_LENGTH + 3 + 256 + 32] = { 0 };
	DWORD desktopnamelen = MAX_COMPUTERNAME_LENGTH + 1 + 256 + 32;
	memset((char*)desktopname, 0, sizeof(desktopname));
	if (GetComputerName(desktopname, &desktopnamelen))
	{
		// Make the name lowercase
		for (size_t x = 0; x < strlen(desktopname); x++)
		{
			desktopname[x] = tolower(desktopname[x]);
		}
		// Check for the presence of "." in the string (then it's presumably an IP adr)
		if (strchr(desktopname, '.') != NULL) fIP = true;
	}
	else
	{
		strcpy_s(desktopname, NXVNC_PRODUCT_NAME);
	}

	// We add the IP address(es) to the computer name, if possible and necessary
	if (!fIP)
	{
		char szIP[256];
		GetIPString(szIP, sizeof(szIP));
		if (strlen(szIP) > 3 && szIP[0] != 'I' && szIP[0] != 'H')
		{
			strcat_s(desktopname, " ( ");
			strcat_s(desktopname, szIP);
			strcat_s(desktopname, " )");
		}
	}

	strcat_s(desktopname, " - ");
	if (settings->RunningFromExternalService()) strcat_s(desktopname, "service mode");
	else strcat_s(desktopname, "application mode");

	// Send the server format message to the client
	rfbServerInitMsg server_ini{};
	server_ini.format = m_client->m_encodemgr.m_buffer->GetLocalFormat();

	// Endian swaps
	// Modif sf@2002 - Scaling
	server_ini.framebufferWidth = Swap16IfLE(m_client->m_ScaledScreen.br.x - m_client->m_ScaledScreen.tl.x);
	server_ini.framebufferHeight = Swap16IfLE(m_client->m_ScaledScreen.br.y - m_client->m_ScaledScreen.tl.y);

	server_ini.format.redMax = Swap16IfLE(server_ini.format.redMax);
	server_ini.format.greenMax = Swap16IfLE(server_ini.format.greenMax);
	server_ini.format.blueMax = Swap16IfLE(server_ini.format.blueMax);

	CARD32 nNameLength = (CARD32)strlen(desktopname);

	server_ini.nameLength = Swap32IfLE(nNameLength);

	//adzm 2010-09 - minimize packets. SendExact flushes the queue.
	if (!m_socket->SendExactQueue((char*)&server_ini, sizeof(server_ini)))
	{
		m_server->RemoveClient(m_client->GetClientId());
		return;
	}
	if (!m_socket->SendExact(desktopname, nNameLength))
	{
		m_server->RemoveClient(m_client->GetClientId());
		return;
	}
	vnclog.Print(LL_INTINFO, VNCLOG("sent pixel format to client\n"));

	// UNLOCK INITIAL SETUP
	// Initial negotiation is complete, so set the protocol ready flag
	m_client->EnableProtocol();

	// Add a fullscreen update to the client's update list
	// sf@2002 - Scaling
	// m_client->m_update_tracker.add_changed(m_client->m_fullscreen);
	{ // RealVNC 336
		std::lock_guard l(m_client->GetUpdateLock());
		m_client->m_update_tracker.add_changed(m_client->m_ScaledScreen);
	}

	// MAIN LOOP
#ifdef _DEBUG
	char			szText[256];
	sprintf_s(szText, " MAIN LOOP \n");
	OutputDebugString(szText);
#endif
	// Set the input thread to a high priority
	if (!SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST))
		vnclog.Print(LL_INTERR, VNCLOG("failed to raise client thread priority: %lu\n"), GetLastError());

	if (m_client->m_encodemgr.m_buffer->m_desktop->InputBlockRequested())
		m_client->RequestInputStateUpdate();
	bool need_to_clear_keyboard = true;
	bool need_blank_on_connect = true;
	bool need_first_keepalive = false;
	bool need_keepalive = false;
	bool need_first_idletime = false;
	bool need_monitor_info = false;
	// adzm - 2010-07 - Extended clipboard
	bool need_notify_extended_clipboard = false;

	while (m_client->cl_connected)
	{
		rfbClientToServerMsg msg{};

		// Ensure that we're running in the correct desktop
		if (desktopSelector::InputDesktopSelected() == 0 && !desktopSelector::SelectDesktop(NULL, &input_desktop))
			break;
		// added jeff
		// 2 May 2008 jdp paquette@atnetsend.net moved so that we're on the right desktop  when we're a service
		// Clear the CapsLock and NumLock keys
		if (m_client->m_keyboardenabled && need_to_clear_keyboard)
		{
			ClearKeyState(VK_CAPITAL);
			// *** JNW - removed because people complain it's wrong
			//ClearKeyState(VK_NUMLOCK);
			ClearKeyState(VK_SCROLL);
			need_to_clear_keyboard = false;
		}
		if (need_blank_on_connect)
		{
			need_blank_on_connect = false;
			if (settings->getBlankOnConnect() && settings->getEnableBlankMonitor() && m_client->m_keyboardenabled &&
				m_client->m_encodemgr.m_buffer->m_desktop->TryAcquireBlock())
				m_client->m_bClientHasBlockedInput = true;
		}
		// Reapply the native input block after Ctrl+Alt+Del.
		m_client->m_encodemgr.m_buffer->m_desktop->UpdateNativeInputBlock(m_client->m_bClientHasBlockedInput);

		if (need_first_keepalive)
		{
			// send first keepalive to let the client know we accepted the encoding request
			m_client->SendServerStateUpdate(rfbKeepAliveInterval, settings->getkeepAliveInterval());
			m_client->SendKeepAlive();
			need_first_keepalive = false;
		}
		if (need_keepalive) {
			m_client->SendKeepAlive();
			need_keepalive = false;
		}

		if (need_first_idletime)
		{
			// send idletime to let the client know we accepted the encoding request
			m_client->SendServerStateUpdate(rfbIdleInputTimeout, settings->getIdleInputTimeout());
			need_first_idletime = false;
		}

		if (need_monitor_info)
		{
			// send idletime to let the client know we accepted the encoding request
			m_client->SendMonitorInfo();
			need_monitor_info = false;
		}

		if (m_client->m_wants_ServerStateUpdates && m_client->m_want_update_state.exchange(false))
		{
			std::lock_guard l(m_client->GetUpdateLock());
			m_client->SendServerStateUpdate(rfbServerRemoteInputsState,
				!m_client->m_encodemgr.m_buffer->m_desktop->InputBlockRequested());
		}
		// adzm - 2010-07 - Extended clipboard
		if (need_notify_extended_clipboard)
		{
			m_client->NotifyExtendedClipboardSupport();
			need_notify_extended_clipboard = false;
		}

		// sf@2002 - v1.1.2
		int nTO = 1; // Type offset
		// Try to read a message ID
		if (!m_socket->ReadExact((char*)&msg.type, sizeof(msg.type)))
		{
			m_client->cl_connected = FALSE;
			break;
		}
/*#ifdef _DEBUG
		char			szText[256];
		sprintf_s(szText, " msg.type %i \n", msg.type);
		OutputDebugString(szText);
#endif*/
		// What to do is determined by the message id
		switch (msg.type)
		{
		case rfbKeepAlive:
			need_keepalive = true;
			break;

		case rfbSetPixelFormat:
			// Read the rest of the message:
			if (!m_socket->ReadExact(((char*)&msg) + nTO, sz_rfbSetPixelFormatMsg - nTO))
			{
				m_client->cl_connected = FALSE;
				break;
			}

			// Swap the relevant bits.
			msg.spf.format.redMax = Swap16IfLE(msg.spf.format.redMax);
			msg.spf.format.greenMax = Swap16IfLE(msg.spf.format.greenMax);
			msg.spf.format.blueMax = Swap16IfLE(msg.spf.format.blueMax);

			// sf@2005 - Additional param for Grey Scale transformation
			m_client->m_encodemgr.EnableGreyPalette((msg.spf.format.pad1 == 1));

			// Prevent updates while the pixel format is changed
			m_client->DisableProtocol();

			// Tell the buffer object of the change
			if (!m_client->m_encodemgr.SetClientFormat(msg.spf.format))
			{
				vnclog.Print(LL_CONNERR, VNCLOG("remote pixel format invalid\n"));

				m_client->cl_connected = FALSE;
			}

			// Set the palette-changed flag, just in case...
			m_client->m_palettechanged = TRUE;

			// Re-enable updates
			m_client->EnableProtocol();

			break;

		case rfbSetEncodings:
			// Read the rest of the message:
			if (!m_socket->ReadExact(((char*)&msg) + nTO, sz_rfbSetEncodingsMsg - nTO))
			{
				m_client->cl_connected = FALSE;
				break;
			}

			// RDV cache
			m_client->m_encodemgr.EnableCache(FALSE);

			// RDV XOR and client detection
			m_client->m_encodemgr.AvailableQueueEnabled(FALSE);
			m_client->m_encodemgr.AvailableZRLE(FALSE);
			m_client->m_encodemgr.AvailableXZ(FALSE);
			m_client->m_encodemgr.AvailableTight(FALSE);

			// sf@2002 - Tight
			m_client->m_encodemgr.SetQualityLevel(-1);
			m_client->m_encodemgr.SetFineQualityLevel(-1);
			m_client->m_encodemgr.SetCompressLevel(6);
			m_client->m_encodemgr.EnableLastRect(FALSE);

			// Tight - CURSOR HANDLING
			m_client->m_encodemgr.EnableXCursor(FALSE);
			m_client->m_encodemgr.EnableRichCursor(FALSE);
			m_client->m_use_PointerPos = FALSE;
			m_server->EnableXRichCursor(FALSE);
			m_client->m_cursor_update_pending = FALSE;
			m_client->m_cursor_update_sent = FALSE;

			// Prevent updates while the encoder is changed
			m_client->DisableProtocol();

			// Read in the preferred encodings
			msg.se.nEncodings = Swap16IfLE(msg.se.nEncodings);
			{
				int x;
				BOOL encoding_set = FALSE;
				bool highResolutionWheelRequested = false;
				bool serverStateRequested = false;
				BOOL gii_set = FALSE;
				// By default, don't use copyrect!
				m_client->m_update_tracker.enable_copyrect(false);

				for (x = 0; x < msg.se.nEncodings; x++)
				{
					CARD32 encoding = 0;

					// Read an encoding in
					if (!m_socket->ReadExact((char*)&encoding, sizeof(encoding)))
					{
						m_client->cl_connected = FALSE;
						break;
					}

					// Is this the CopyRect encoding (a special case)?
					if (Swap32IfLE(encoding) == rfbEncodingCopyRect)
					{
						m_client->m_update_tracker.enable_copyrect(true);
						continue;
					}

					// Is this a NewFBSize encoding request?
					if (Swap32IfLE(encoding) == rfbEncodingNewFBSize) {
						m_client->m_use_NewSWSize = TRUE;
						continue;
					}

					// CACHE RDV
					if (Swap32IfLE(encoding) == rfbEncodingCacheEnable)
					{
						m_client->m_encodemgr.EnableCache(TRUE);
						vnclog.Print(LL_INTINFO, VNCLOG("Cache protocol extension enabled\n"));
						continue;
					}

					// XOR zlib
					if (Swap32IfLE(encoding) == rfbEncodingQueueEnable) {
						m_client->m_encodemgr.AvailableQueueEnabled(TRUE);
						vnclog.Print(LL_INTINFO, VNCLOG("XOR protocol extension enabled\n"));
						continue;
					}

					if (Swap32IfLE(encoding) == rfbEncodingHighResolutionWheel) {
						highResolutionWheelRequested = true;
						continue;
					}

					// Unsupported chat and file transfer extensions: skip them so SetEncoding below does not drop the current encoder.
					if (Swap32IfLE(encoding) == rfbEncodingUnicodeTextChat ||
						Swap32IfLE(encoding) == rfbEncodingChatFileTransfer ||
						Swap32IfLE(encoding) == rfbEncodingFTProtocolVersion)
						continue;

					// Is this a CompressLevel encoding?
					if ((Swap32IfLE(encoding) >= rfbEncodingCompressLevel0) &&
						(Swap32IfLE(encoding) <= rfbEncodingCompressLevel9))
					{
						// Client specified encoding-specific compression level
						int level = (int)(Swap32IfLE(encoding) - rfbEncodingCompressLevel0);
						m_client->m_encodemgr.SetCompressLevel(level);
						vnclog.Print(LL_INTINFO, VNCLOG("compression level requested: %d\n"), level);
						continue;
					}

					// Is this a QualityLevel encoding?
					if ((Swap32IfLE(encoding) >= rfbEncodingQualityLevel0) &&
						(Swap32IfLE(encoding) <= rfbEncodingQualityLevel9))
					{
						// Client specified image quality level used for JPEG compression
						int level = (int)(Swap32IfLE(encoding) - rfbEncodingQualityLevel0);
						m_client->m_encodemgr.SetQualityLevel(level);
						vnclog.Print(LL_INTINFO, VNCLOG("image quality level requested: %d\n"), level);
						continue;
					}

					// Is this a FineQualityLevel encoding?
					if ((Swap32IfLE(encoding) >= rfbEncodingFineQualityLevel0) &&
						(Swap32IfLE(encoding) <= rfbEncodingFineQualityLevel100))
					{
						// Client specified fine-grained image quality level used for JPEG compression
						int level = (int)(Swap32IfLE(encoding) - rfbEncodingFineQualityLevel0);
						m_client->m_encodemgr.SetFineQualityLevel(level);
						vnclog.Print(LL_INTINFO, VNCLOG("fine-grained image quality level requested: %d\n"), level);
						continue;
					}

					// Is this a Subsamp encoding?
					if ((Swap32IfLE(encoding) >= rfbEncodingSubsamp1X) &&
						(Swap32IfLE(encoding) <= rfbEncodingSubsamp16X))
					{
						// Client specified subsampling used for JPEG compression
						int subsamp = (int)(Swap32IfLE(encoding) - rfbEncodingSubsamp1X);
						m_client->m_encodemgr.SetSubsampling((subsamp_type)subsamp);
						vnclog.Print(LL_INTINFO, VNCLOG("subsampling requested: %d\n"), subsamp);
						continue;
					}

					// Is this a LastRect encoding request?
					if (Swap32IfLE(encoding) == rfbEncodingLastRect) {
						m_client->m_encodemgr.EnableLastRect(TRUE); // We forbid Last Rect for now
						vnclog.Print(LL_INTINFO, VNCLOG("LastRect protocol extension enabled\n"));
						continue;
					}

					// Is this an XCursor encoding request?
					if (Swap32IfLE(encoding) == rfbEncodingXCursor) {
						m_client->m_encodemgr.EnableXCursor(TRUE);
						m_server->EnableXRichCursor(TRUE);
						m_client->m_encodemgr.m_buffer->m_desktop->requestMouseShapeUpdate();
						vnclog.Print(LL_INTINFO, VNCLOG("X-style cursor shape updates enabled\n"));
						continue;
					}

					// Is this a RichCursor encoding request?
					if (Swap32IfLE(encoding) == rfbEncodingRichCursor) {
						m_client->m_encodemgr.EnableRichCursor(TRUE);
						m_server->EnableXRichCursor(TRUE);
						m_client->m_encodemgr.m_buffer->m_desktop->requestMouseShapeUpdate();
						vnclog.Print(LL_INTINFO, VNCLOG("Full-color cursor shape updates enabled\n"));
						continue;
					}

					// Is this a PointerPos encoding request? nyama/marscha - PointerPos
					if (Swap32IfLE(encoding) == rfbEncodingPointerPos) {
						m_client->m_use_PointerPos = TRUE;
						vnclog.Print(LL_INTINFO, VNCLOG("PointerPos protocol extension enabled\n"));
						continue;
					}
					// 21 March 2008 jdp - client wants server state updates
					if (Swap32IfLE(encoding) == rfbEncodingServerState) {
						serverStateRequested = true;
						m_client->m_wants_ServerStateUpdates = true;
						settings->EnableServerStateUpdates(true);
						vnclog.Print(LL_INTINFO, VNCLOG("ServerState protocol extension enabled\n"));
						continue;
					}
					// 21 March 2008 jdp  - client wants keepalive messages
					if (Swap32IfLE(encoding) == rfbEncodingpseudoSession) {
						m_client->m_session_supported = true;
						vnclog.Print(LL_INTINFO, VNCLOG("KeepAlive protocol extension enabled\n"));
						continue;
					}

					if (Swap32IfLE(encoding) == rfbEncodingEnableKeepAlive) {
						m_client->m_wants_KeepAlive = true;
						settings->EnableKeepAlives(true);
						need_first_keepalive = true;
						vnclog.Print(LL_INTINFO, VNCLOG("KeepAlive protocol extension enabled\n"));
						continue;
					}

					if (Swap32IfLE(encoding) == rfbEncodingEnableIdleTime) {
						need_first_idletime = true;
						vnclog.Print(LL_INTINFO, VNCLOG("IdleTime protocol extension enabled\n"));
						continue;
					}

					if (Swap32IfLE(encoding) == rfbEncodingMonitorInfo) {
						need_monitor_info = true;
						vnclog.Print(LL_INTINFO, VNCLOG("IdleTime protocol extension enabled\n"));
						continue;
					}

					// adzm - 2010-07 - Extended clipboard
					if (Swap32IfLE(encoding) == rfbEncodingExtendedClipboard) {
						need_notify_extended_clipboard = true;
						m_client->m_clipboard.settings.m_bSupportsEx = true;
						vnclog.Print(LL_INTINFO, VNCLOG("Extended clipboard protocol extension enabled\n"));
						continue;
					}

					if (Swap32IfLE(encoding) == rfbEncodingGII) {
						vnclog.Print(LL_INTINFO, VNCLOG("Gii Encoding found\n"));
						gii_set = TRUE;
						continue;
					}

					// RDV - We try to detect which type of viewer tries to connect
					if (Swap32IfLE(encoding) == rfbEncodingZRLE) {
						m_client->m_encodemgr.AvailableZRLE(TRUE);
						vnclog.Print(LL_INTINFO, VNCLOG("ZRLE found \n"));
					}
					if (Swap32IfLE(encoding) == rfbEncodingXZ) {
						m_client->m_encodemgr.AvailableXZ(TRUE);
						vnclog.Print(LL_INTINFO, VNCLOG("XZ found \n"));
					}

					if (Swap32IfLE(encoding) == rfbEncodingTight) {
						m_client->m_encodemgr.AvailableTight(TRUE);
						vnclog.Print(LL_INTINFO, VNCLOG("Tight found\n"));
					}

					// Have we already found a suitable encoding?
					if (!encoding_set)
					{
						// No, so try the buffer to see if this encoding will work...
						std::lock_guard l(m_client->GetUpdateLock());
						if (m_client->m_encodemgr.SetEncoding(Swap32IfLE(encoding), FALSE))
							encoding_set = TRUE;
					}
				}
				// If no encoding worked then default to RAW!
				if (!encoding_set)
				{
					vnclog.Print(LL_INTINFO, VNCLOG("defaulting to raw encoder\n"));
					std::lock_guard l(m_client->GetUpdateLock());
					if (!m_client->m_encodemgr.SetEncoding(Swap32IfLE(rfbEncodingRaw), FALSE))
					{
						vnclog.Print(LL_INTERR, VNCLOG("failed to select raw encoder!\n"));

						m_client->cl_connected = FALSE;
					}
				}

				// Acknowledge only after reading the entire list, regardless of order.
				if (m_client->cl_connected && highResolutionWheelRequested && serverStateRequested) {
					m_client->m_supportsHighResolutionWheel = true;
					m_client->SendServerStateUpdate(rfbHighResolutionWheelState, rfbServerState_Enabled);
				}

				if (!m_client->m_use_PointerPos) {					
					m_client->m_use_PointerPos = FALSE;
					if (!m_client->m_ForceCursorShape) {
						m_server->EnableXRichCursor(FALSE);
						m_client->m_cursor_update_pending = FALSE;
						m_client->m_cursor_update_sent = FALSE;
						m_client->m_encodemgr.EnableXCursor(FALSE);
						m_client->m_encodemgr.EnableRichCursor(FALSE);
					}
				}

				// sf@2002 - For now we disable cache protocol when more than one client are connected
				// (But the cache buffer (if exists) is kept intact (for XORZlib usage))
				if (m_server->AuthClientCount() > 1)
					m_server->DisableCacheForAllClients();
				// Gii encoding requested (MC Multitouch Extensions)
				if (gii_set && InjectTouchInputUVNC != NULL && InitializeTouchInjectionUVNC != NULL && m_client->m_GiiEnabled)
				{
					InitGiiVersion();
				}
			}

			// Re-enable updates
			m_client->client_settings_passed = true;
			m_client->EnableProtocol();
			break;

		case rfbGIIMessage:
		{
			// Read the subtype and length of the message:
			uint8_t subType = 0;
			uint16_t lengthMsg = 0;
			bool bigEndian = false;
			std::lock_guard ll(m_client->GetUpdateLock());
			if (!m_socket->ReadExact((char*)&subType, sizeof(subType)))
			{
				vnclog.Print(LL_INTERR, VNCLOG("GII:Extension Reading subtype failed !\n"));
				m_client->cl_connected = FALSE;
				break;
			}
			if (!m_socket->ReadExact((char*)&lengthMsg, sizeof(lengthMsg)))
			{
				vnclog.Print(LL_INTERR, VNCLOG("GII:Extension Reading length failed !\n"));
				m_client->cl_connected = FALSE;
				break;
			}
			//unmask big endian flag
			if (subType & 0x80)
			{
				bigEndian = true;
				//format is big endian, convert to multi byte data to little
				lengthMsg = Swap16IfLE(lengthMsg);
				//mask subtype
				subType &= 0x7f;
			}
			// process Gii Message
			switch (subType) {
			case _rfbGIIEventInjection:
			{
				if (!m_client->m_GiiEnabled) {
					vnclog.Print(LL_INTERR, VNCLOG("GIIExtension not supported in readonly mode\n"));
					m_client->cl_connected = FALSE;
					break;
				}
				rfbGIIValuatorEventMsg rfbGIIValutorEvent{};
				rfbGIIValutorEvent.header.messageType = rfbGIIMessage;
				rfbGIIValutorEvent.header.subType = subType;
				rfbGIIValutorEvent.header.length = lengthMsg;
				// read rest of client's inject data
				if (!m_socket->ReadExact((char*)(&rfbGIIValutorEvent) + sz_rfbGIIMsgHeader, sizeof(rfbGIIValutorEvent) - sz_rfbGIIMsgHeader))
				{
					vnclog.Print(LL_INTERR, VNCLOG("GIIExtension reading client creation failed\n"));
					m_client->cl_connected = FALSE;
					break;
				}
				if (bigEndian)
				{
					rfbGIIValutorEvent.padding = Swap16IfLE(rfbGIIValutorEvent.padding);
					rfbGIIValutorEvent.deviceOrigin = Swap32IfLE(rfbGIIValutorEvent.deviceOrigin);
					rfbGIIValutorEvent.first = Swap32IfLE(rfbGIIValutorEvent.first);
					rfbGIIValutorEvent.count = Swap32IfLE(rfbGIIValutorEvent.count);
				}
				/////////////////////////////////////////////////////////////////////////////////////////
				/////////////////////////////////////////////////////////////////////////////////////////
				/////////////////////////////////////////////////////////////////////////////////////////
				if (rfbGIIValutorEvent.first == 0 || rfbGIIValutorEvent.first > 254) {
					vnclog.Print(LL_INTERR, VNCLOG("GII: invalid touch point count %u\n"), rfbGIIValutorEvent.first);
					m_client->cl_connected = FALSE;
					break;
				}
				{
					MyTouchINfo* TI = NULL;
					TI = new MyTouchINfo[rfbGIIValutorEvent.first];
					for (unsigned int j = 0; j < rfbGIIValutorEvent.first; j++)
					{
						DWORD ValuatorFlag = 0;
						DWORD ValuatorTouch_Id = 0;
						DWORD ValuatorTouch_Position16XY = 0;
						DWORD ValuatorTouch_Area = 0;
						DWORD ValuatorTouch_Pressure = 0;
						DWORD ValuatorTime_msec = 0;
						DWORD64 ValuatorTime_usec = 0;

						if (!m_socket->ReadExact((char*)&ValuatorFlag, sizeof(DWORD))) {
							vnclog.Print(LL_INTERR, VNCLOG("GIIExtension reading TouchINfo failed\n"));
							m_client->cl_connected = FALSE;
							break;
						}
						if (bigEndian) ValuatorFlag = Swap32IfLE(ValuatorFlag);

						if (!m_socket->ReadExact((char*)&ValuatorTouch_Id, sizeof(DWORD))) {
							vnclog.Print(LL_INTERR, VNCLOG("GIIExtension reading TouchINfo failed\n"));
							m_client->cl_connected = FALSE;
							break;
						}
						if (bigEndian) ValuatorTouch_Id = Swap32IfLE(ValuatorTouch_Id);
						TI[j].TouchId = ValuatorTouch_Id;

						if (!m_socket->ReadExact((char*)&ValuatorTouch_Position16XY, sizeof(DWORD))) {
							vnclog.Print(LL_INTERR, VNCLOG("GIIExtension reading TouchINfo failed\n"));
							m_client->cl_connected = FALSE;
							break;
						}
						if (bigEndian) ValuatorTouch_Position16XY = Swap32IfLE(ValuatorTouch_Position16XY);
						if (ValuatorFlag & LANGE_16_flag)
						{
							TI[j].X = ((ValuatorTouch_Position16XY & 0xffff0000) >> 16);
							TI[j].Y = ((ValuatorTouch_Position16XY & 0x0000ffff));
						}
						else
						{
							vnclog.Print(LL_INTERR, VNCLOG("Only 16-bit XT supported\n"));
							m_client->cl_connected = FALSE;
							break;
						}

						if (ValuatorFlag & S1_flag)
						{
							if (!m_socket->ReadExact((char*)&ValuatorTouch_Area, sizeof(DWORD))) {
								vnclog.Print(LL_INTERR, VNCLOG("GIIExtension reading TouchINfo failed\n"));
								m_client->cl_connected = FALSE;
								break;
							}
							if (bigEndian) ValuatorTouch_Area = Swap32IfLE(ValuatorTouch_Area);
							TI[j].ContactWidth = ((ValuatorTouch_Area & 0xffff0000) >> 16);
							TI[j].ContactHeight = ((ValuatorTouch_Area & 0x0000ffff));
						}
						else
						{
							TI[j].ContactWidth = 4;
							TI[j].ContactHeight = 4;
						}

						if (ValuatorFlag & PR_flag)
							if (!m_socket->ReadExact((char*)&ValuatorTouch_Pressure, sizeof(DWORD))) {
								vnclog.Print(LL_INTERR, VNCLOG("GIIExtension reading TouchINfo failed\n"));
								m_client->cl_connected = FALSE;
								break;
							}
						if (bigEndian) ValuatorTouch_Pressure = Swap32IfLE(ValuatorTouch_Pressure);

						if (ValuatorFlag & TI_flag)
							if (!m_socket->ReadExact((char*)&ValuatorTime_msec, sizeof(DWORD))) {
								vnclog.Print(LL_INTERR, VNCLOG("GIIExtension reading TouchINfo failed\n"));
								m_client->cl_connected = FALSE;
								break;
							}
						if (bigEndian) ValuatorTime_msec = Swap32IfLE(ValuatorTime_msec);

						if (ValuatorFlag & HC_flag)
							if (!m_socket->ReadExact((char*)&ValuatorTime_usec, sizeof(DWORD64))) {
								vnclog.Print(LL_INTERR, VNCLOG("GIIExtension reading TouchINfo failed\n"));
								m_client->cl_connected = FALSE;
								break;
							}
						int endianTest = 1;
						if (bigEndian) ValuatorTime_usec = Swap64IfLE(ValuatorTime_usec);

						TI[j].pointerflag = POINTER_FLAG_NONE;

						if (point_status && TI[j].TouchId < nr_points)  // protect point_status array, else wrong value crash
						{
							if (ValuatorFlag & PF_flag)
							{
								if (point_status[TI[j].TouchId] == 1)
								{
									//move
									TI[j].pointerflag |= POINTER_FLAG_UPDATE;
									TI[j].pointerflag |= POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT;
								}
								else
								{
									//down
									TI[j].pointerflag |= POINTER_FLAG_DOWN;
									TI[j].pointerflag |= POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT;
									point_status[TI[j].TouchId] = 1;
								}
							}
							else
							{
								// UP
								TI[j].pointerflag |= POINTER_FLAG_UP;
								point_status[TI[j].TouchId] = 0;
							}
						}

						TI[j].time = 0;
					}
					//////////////////////////////////////////////////
					// Copy src from dll
					//////////////////////////////////////////////////
					MyTouchINfo* ti_array = TI;
					BOOL value = FALSE;
					POINTER_TOUCH_INFO *contact = NULL;
					if (rfbGIIValutorEvent.first > 254) goto mydllend;  // early check above guarantees this, kept as defense-in-depth
					contact = new POINTER_TOUCH_INFO[rfbGIIValutorEvent.first];
					if (contact == NULL)  goto mydllend;
					memset(contact, 0, sizeof(POINTER_TOUCH_INFO) * rfbGIIValutorEvent.first);

					for (unsigned int i = 0; i < rfbGIIValutorEvent.first; i++)
					{
						contact[i].pointerInfo.pointerType = PT_TOUCH; //we're sending touch input
						contact[i].pointerInfo.ptPixelLocation.x = ti_array[i].X;
						contact[i].pointerInfo.ptPixelLocation.y = ti_array[i].Y;

						contact[i].pointerInfo.dwTime = ti_array[i].time;

						contact[i].touchFlags = TOUCH_FLAG_NONE;
						contact[i].touchMask = TOUCH_MASK_CONTACTAREA | TOUCH_MASK_ORIENTATION | TOUCH_MASK_PRESSURE;
						contact[i].orientation = 90;
						contact[i].pressure = 32000;

						contact[i].rcContact.top = contact[i].pointerInfo.ptPixelLocation.y - ti_array[i].ContactHeight / 2;
						contact[i].rcContact.bottom = contact[i].pointerInfo.ptPixelLocation.y + ti_array[i].ContactHeight / 2;
						contact[i].rcContact.left = contact[i].pointerInfo.ptPixelLocation.x - ti_array[i].ContactWidth / 2;
						contact[i].rcContact.right = contact[i].pointerInfo.ptPixelLocation.x + ti_array[i].ContactWidth / 2;

						contact[i].pointerInfo.pointerId = ti_array[i].TouchId;          //contact 0
						contact[i].pointerInfo.pointerFlags = ti_array[i].pointerflag;
					}
					value = InjectTouchInputUVNC(rfbGIIValutorEvent.first, contact);
#ifdef _DEBUG
					if (value == 0) sprintf_s(szText, "FAIL index %d %i\n", GetLastError(), rfbGIIValutorEvent.first);
					else sprintf_s(szText, "OK number points %i\n", rfbGIIValutorEvent.first);
					OutputDebugString(szText);
#endif
					delete[]contact;
				mydllend:
					//////////////////////////////////////////////////
					if (TI) delete[]TI;
				}
				/////////////////////////////////////////////////////////////////////////////////////////
				/////////////////////////////////////////////////////////////////////////////////////////
				/////////////////////////////////////////////////////////////////////////////////////////
			}
			break;

			case _rfbGIIVersionMessage:
			{
				if (!m_client->m_GiiEnabled) {
					vnclog.Print(LL_INTERR, VNCLOG("GIIExtension not supported in readonly mode\n"));
					m_client->cl_connected = FALSE;
					break;
				}
				uint16_t clientVersion = 0;
				//check length
				vnclog.Print(LL_INTINFO, VNCLOG("GII: Get Subtype _rfbGIIVersionMessage \n"));
				if (lengthMsg != sizeof(clientVersion))
				{
					vnclog.Print(LL_INTERR, VNCLOG("GII:Extension invalid length: %d\n"), clientVersion);
					m_client->cl_connected = FALSE;
					break;
				}
				// read client's version info and process
				if (!m_socket->ReadExact((char*)&clientVersion, sizeof(clientVersion)))
				{
					vnclog.Print(LL_INTERR, VNCLOG("GIIExtension reading client version failed\n"));
					m_client->cl_connected = FALSE;
					break;
				}
				if (bigEndian)
				{
					clientVersion = Swap16IfLE(clientVersion);
				}
				if ((clientVersion < rfbGIIMinVersion || clientVersion > rfbGIIMaxVersion))           //TBR
				{
					vnclog.Print(LL_INTERR, VNCLOG("GII: Extension client version invalid number: %d\n"), clientVersion);
					m_client->cl_connected = FALSE;
					break;
				}
				break;
			}

			case _rfbGIIDeviceCreation:
			{
				if (!m_client->m_GiiEnabled) {
					vnclog.Print(LL_INTERR, VNCLOG("GIIExtension not supported in readonly mode\n"));
					m_client->cl_connected = FALSE;
					break;
				}
				rfbGIIClientDeviceCreationMsg rfbGIIClientDeviceCreation{};
				//prepare already known data
				std::lock_guard ll(m_client->GetUpdateLock());
				vnclog.Print(LL_INTINFO, VNCLOG("GII: Get Subtype _rfbGIIDeviceCreation \n"));
				rfbGIIClientDeviceCreation.header.messageType = rfbGIIMessage;
				rfbGIIClientDeviceCreation.header.subType = subType;
				rfbGIIClientDeviceCreation.header.length = lengthMsg;
				// read rest of client's creation data
				if (!m_socket->ReadExact((char*)(&rfbGIIClientDeviceCreation) + sz_rfbGIIMsgHeader, sizeof(rfbGIIClientDeviceCreation) - sz_rfbGIIMsgHeader))
				{
					vnclog.Print(LL_INTERR, VNCLOG("GIIExtension reading client creation failed\n"));
					m_client->cl_connected = FALSE;
					break;
				}
				if (bigEndian)
				{
					rfbGIIClientDeviceCreation.vendorID = Swap32IfLE(rfbGIIClientDeviceCreation.vendorID);
					rfbGIIClientDeviceCreation.productID = Swap32IfLE(rfbGIIClientDeviceCreation.productID);
					rfbGIIClientDeviceCreation.eventMask = Swap32IfLE(rfbGIIClientDeviceCreation.eventMask);
					rfbGIIClientDeviceCreation.numRegisters = Swap32IfLE(rfbGIIClientDeviceCreation.numRegisters);
					rfbGIIClientDeviceCreation.numValuators = Swap32IfLE(rfbGIIClientDeviceCreation.numValuators);
					rfbGIIClientDeviceCreation.numButtons = Swap32IfLE(rfbGIIClientDeviceCreation.numButtons);                                                                                                         rfbGIIClientDeviceCreation.vendorID = Swap32IfLE(rfbGIIClientDeviceCreation.vendorID);
				}
				if (rfbGIIClientDeviceCreation.numValuators == 0 || rfbGIIClientDeviceCreation.numValuators > 10)
				{
					vnclog.Print(LL_INTERR, VNCLOG("GIIExtension reading device creation, invalid amount of valuators\n"));
					m_client->cl_connected = FALSE;
					break;
				}
				else
				{
					//read all valutor
					rfbGIIValuatorMsg rfbGIIValutor{};
					for (unsigned int i = 0; i < rfbGIIClientDeviceCreation.numValuators; i++)
					{
						if (!m_socket->ReadExact((char*)&rfbGIIValutor, sizeof(rfbGIIValutor)))
						{
							vnclog.Print(LL_INTERR, VNCLOG("GIIExtension reading device creation valuators failed\n"));
							m_client->cl_connected = FALSE;
							break;
						}
						else
						{
							if (bigEndian)
							{
								rfbGIIValutor.index = Swap32IfLE(rfbGIIValutor.index);
								rfbGIIValutor.rangeMin = Swap32IfLE(rfbGIIValutor.rangeMin);
								rfbGIIValutor.rangeCenter = Swap32IfLE(rfbGIIValutor.rangeCenter);
								rfbGIIValutor.rangeMax = Swap32IfLE(rfbGIIValutor.rangeMax);
								rfbGIIValutor.SIUnit = Swap32IfLE(rfbGIIValutor.SIUnit);
								rfbGIIValutor.SIAdd = Swap32IfLE(rfbGIIValutor.SIAdd);
								rfbGIIValutor.SIMul = Swap32IfLE(rfbGIIValutor.SIMul);
								rfbGIIValutor.SIDiv = Swap32IfLE(rfbGIIValutor.SIDiv);
								rfbGIIValutor.SIShift = Swap32IfLE(rfbGIIValutor.SIShift);
							}
							//send device origin //TBR
							rfbGIIServerDeviceCreationMsg rfbGIIServerDeviceCreation{};
							// Generate the server's creation message
							rfbGIIServerDeviceCreation.header.messageType = rfbGIIMessage;
							rfbGIIServerDeviceCreation.header.subType = rfbGIIDeviceCreation;
							//rfbGIIServerDeviceCreation.header.subType =  2; //no use of little endian
							rfbGIIServerDeviceCreation.header.length = 4;
							rfbGIIServerDeviceCreation.header.length = Swap16IfLE(rfbGIIServerDeviceCreation.header.length);
							rfbGIIServerDeviceCreation.deviceOrigin = 1;       //TBR
							rfbGIIServerDeviceCreation.deviceOrigin = Swap32IfLE(rfbGIIServerDeviceCreation.deviceOrigin);
							// Send our protocol version, and get the client's protocol version

							vnclog.Print(LL_INTERR, VNCLOG("GIIExtension writing device creation\n"));
							if (!m_socket->SendExactQueue((char*)&rfbGIIServerDeviceCreation, sz_rfbGIIServerDeviceCreationMsg))
							{
								vnclog.Print(LL_INTERR, VNCLOG("GIIExtension writing device creation failed\n"));
								m_client->cl_connected = FALSE;
								break;
							}

							if (rfbGIIClientDeviceCreation.numButtons == 0 ||
								rfbGIIClientDeviceCreation.numButtons >= 254) {
								vnclog.Print(LL_INTERR, VNCLOG("GII: invalid numButtons %u\n"), rfbGIIClientDeviceCreation.numButtons);
								m_client->cl_connected = FALSE;
								break;
							}
							InitializeTouchInjectionUVNC(rfbGIIClientDeviceCreation.numButtons, TOUCH_FEEDBACK_DEFAULT);
							if (point_status) { delete[] point_status; point_status = NULL; }
							nr_points = rfbGIIClientDeviceCreation.numButtons;
							point_status = new bool[nr_points]();  // value-initialized to false
						}
					}
				}
				break;
			}

			case _rfbGIIDeviceDestruction:
				if (!m_client->m_GiiEnabled) {
					vnclog.Print(LL_INTERR, VNCLOG("GIIExtension not supported in readonly mode\n"));
					m_client->cl_connected = FALSE;
					break;
				}
				//not yet implemented
				vnclog.Print(LL_INTERR, VNCLOG("GIIExtension writing device creation failed\n"));
				m_client->cl_connected = FALSE;
				break;

			default:
				vnclog.Print(LL_INTERR, VNCLOG("GII: Extension invalid subtype: %d\n"), subType);
				m_client->cl_connected = FALSE;
				break;
			}
		}
		break;

		case rfbFramebufferUpdateRequest:
			if (!m_socket->ReadExact(((char*)&msg) + nTO, sz_rfbFramebufferUpdateRequestMsg - nTO))
			{
				m_client->cl_connected = FALSE;
				break;
			}

			// A viewer can start with an incremental request; its first image still needs a
			// full update and a capture check, which marks its initial capture done.
			if (m_client->m_firstUpdateRequest) {
				m_client->m_firstUpdateRequest = false;
				msg.fur.incremental = 0;
			}
			if (!m_client->NotifyUpdate(msg.fur))
				m_client->cl_connected = FALSE;
			break;

		case rfbKeyEvent:
			// Read the rest of the message:
			if (m_socket->ReadExact(((char*)&msg) + nTO, sz_rfbKeyEventMsg - nTO))
			{
				if (PreConnect)
				{
					msg.ke.key = Swap32IfLE(msg.ke.key);
					if (msg.ke.down != 0)
					{
						int index = msg.ke.key - 97;
						HANDLE		hprconnectevent = NULL;
						if (index > -1 && index < 100)
						{
							PreConnectID = m_client->m_encodemgr.m_buffer->m_desktop->sesmsg[index].ID;
							hprconnectevent = OpenEvent(EVENT_MODIFY_STATE, FALSE, NXVNC_EVENT_PRECONNECT);
							HANDLE m_hFileMa = NULL;
							m_hFileMa = OpenFileMapping(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, NXVNC_MAPPING_PRECONNECT);
							PVOID data = NULL;
							if (m_hFileMa) data = MapViewOfFile(m_hFileMa, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, 0);
							int* mydata = (int*)data;
							if (data) *mydata = PreConnectID;
							if (data) UnmapViewOfFile(data);
							if (m_hFileMa != NULL) CloseHandle(m_hFileMa);
							if (hprconnectevent) SetEvent(hprconnectevent);
							if (hprconnectevent) CloseHandle(hprconnectevent);
						}
					}
				}
				else
				{
					if (m_client->m_keyboardenabled)
					{
						msg.ke.key = Swap32IfLE(msg.ke.key);

						// Get the keymapper to do the work
						// m_client->m_keymap.DoXkeysym(msg.ke.key, msg.ke.down);
						vncKeymap::keyEvent(msg.ke.key, (0 != msg.ke.down), m_client->m_jap, m_client->m_unicode);
					}
				}
			}
			m_client->TriggerUpdate();
			break;

		case rfbHighResolutionWheel:
		case rfbPointerEvent:
		{
			const bool preciseWheel = msg.type == rfbHighResolutionWheel;
			const int size = preciseWheel ? sz_rfbHighResolutionWheelMsg : sz_rfbPointerEventMsg;
			unsigned wheelAxis = rfbWheelVertical;
			int wheelDelta = 0;
			// Use the same type offset as the legacy pointer path.
			if (m_socket->ReadExact(((char*)&msg) + nTO, size - nTO))
			{
				if (preciseWheel) {
					unsigned x, y;
					rfb::Rect bounds = m_client->m_encodemgr.m_buffer->GetViewerSize();
					if (!m_client->m_supportsHighResolutionWheel ||
						!DecodeHighResolutionWheel(msg.wheel, bounds.width(), bounds.height(),
							wheelAxis, wheelDelta, x, y)) {
						vnclog.Print(LL_CONNERR, VNCLOG("Invalid or unnegotiated high-resolution wheel message\n"));
						m_client->cl_connected = FALSE;
						break;
					}
					if (!wheelDelta) break;
					// Reuse pointer permissions, collaboration, scaling and injection below.
					// Wheel input does not change the state of any mouse button.
					msg.pe.type = rfbPointerEvent;
					msg.pe.buttonMask = m_client->m_ptrevent.buttonMask;
					msg.pe.x = Swap16IfLE(x);
					msg.pe.y = Swap16IfLE(y);
				}
				if (PreConnect) break;
				if (m_client->m_pointerenabled)
				{
					// Convert the coords to Big Endian
					// Modif sf@2002 - Scaling
					msg.pe.x = (Swap16IfLE(msg.pe.x));
					msg.pe.y = (Swap16IfLE(msg.pe.y));
					//Error, msd.pe.x is defined as unsigned while with a negative secondary screen it's negative
					//offset need to be used later in this function
					msg.pe.x = (msg.pe.x) * m_client->m_nScale;
					msg.pe.y = (msg.pe.y) * m_client->m_nScale;

					// Work out the flags for this event
					DWORD flags = MOUSEEVENTF_ABSOLUTE;
					const vncClient::PointerOrigin origin = m_client->TakePointerOrigin();

					if (msg.pe.x != m_client->m_ptrevent.x ||
						msg.pe.y != m_client->m_ptrevent.y ||
						origin.changed)
						flags |= MOUSEEVENTF_MOVE;
					if ((msg.pe.buttonMask & rfbButton1Mask) !=
						(m_client->m_ptrevent.buttonMask & rfbButton1Mask))
					{
						if (GetSystemMetrics(SM_SWAPBUTTON))
							flags |= (msg.pe.buttonMask & rfbButton1Mask)
							? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP;
						else
							flags |= (msg.pe.buttonMask & rfbButton1Mask)
							? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
					}
					if ((msg.pe.buttonMask & rfbButton2Mask) !=
						(m_client->m_ptrevent.buttonMask & rfbButton2Mask))
					{
						flags |= (msg.pe.buttonMask & rfbButton2Mask)
							? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP;
					}
					if ((msg.pe.buttonMask & rfbButton3Mask) !=
						(m_client->m_ptrevent.buttonMask & rfbButton3Mask))
					{
						if (GetSystemMetrics(SM_SWAPBUTTON))
							flags |= (msg.pe.buttonMask & rfbButton3Mask)
							? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
						else
							flags |= (msg.pe.buttonMask & rfbButton3Mask)
							? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP;
					}

					if (settings->getCollabo()) {
						if ((msg.pe.buttonMask & rfbButton1Mask) != (m_client->m_ptrevent.buttonMask & rfbButton1Mask) ||
							(msg.pe.buttonMask & rfbButton2Mask) != (m_client->m_ptrevent.buttonMask & rfbButton2Mask) ||
							(msg.pe.buttonMask & rfbButton1Mask) != (m_client->m_ptrevent.buttonMask & rfbButton1Mask)) {
							if (!m_client->has_mouse) {
								m_client->ask_mouse = true;
								m_server->SetHasMouse();
							}
						}

						if (!m_client->has_mouse) {
							int xx = msg.pe.x - GetSystemMetrics(SM_XVIRTUALSCREEN) + origin.x;
							int yy = msg.pe.y - GetSystemMetrics(SM_YVIRTUALSCREEN) + origin.y;
							if (m_client->simulateCursor)
								m_client->simulateCursor->moveCursor(xx, yy);
							break;
						}
					}

					// Preserve precise deltas; legacy wheel buttons represent full detents.
					DWORD wheel_movement = 0;
					if (preciseWheel) {
						flags |= wheelAxis == rfbWheelVertical ? MOUSEEVENTF_WHEEL : MOUSEEVENTF_HWHEEL;
						wheel_movement = (DWORD)wheelDelta;
					}
					else if (m_client->m_encodemgr.IsMouseWheelTight())
					{
						if ((msg.pe.buttonMask & rfbButton4Mask) != 0 &&
							(m_client->m_ptrevent.buttonMask & rfbButton4Mask) == 0)
						{
							flags |= MOUSEEVENTF_WHEEL;
							wheel_movement = (DWORD)+120;
						}
						else if ((msg.pe.buttonMask & rfbButton5Mask) != 0 &&
							(m_client->m_ptrevent.buttonMask & rfbButton5Mask) == 0)
						{
							flags |= MOUSEEVENTF_WHEEL;
							wheel_movement = (DWORD)-120;
						}
						else if ((msg.pe.buttonMask & rfbButton6Mask) != 0 &&
							(m_client->m_ptrevent.buttonMask & rfbButton6Mask) == 0)
						{
							flags |= MOUSEEVENTF_HWHEEL;
							wheel_movement = (DWORD)-120;
						}
						else if ((msg.pe.buttonMask & rfbButton7Mask) != 0 &&
							(m_client->m_ptrevent.buttonMask & rfbButton7Mask) == 0)
						{
							flags |= MOUSEEVENTF_HWHEEL;
							wheel_movement = (DWORD)+120;
						}
					}
					else
					{
						// RealVNC 335 Mouse wheel support
						if (msg.pe.buttonMask & rfbWheelUpMask) {
							flags |= MOUSEEVENTF_WHEEL;
							wheel_movement = WHEEL_DELTA;
						}
						if (msg.pe.buttonMask & rfbWheelDownMask) {
							flags |= MOUSEEVENTF_WHEEL;
							wheel_movement = -WHEEL_DELTA;
						}
						// UltraVNC horizontal wheel
						if (msg.pe.buttonMask & rfbWheelRightMask) {
							flags |= MOUSEEVENTF_HWHEEL;
							wheel_movement = WHEEL_DELTA;
						}
						if (msg.pe.buttonMask & rfbWheelLeftMask) {
							flags |= MOUSEEVENTF_HWHEEL;
							wheel_movement = -WHEEL_DELTA;
						}
					}

					// Generate coordinate values
					// bug fix John Latino
					// offset for multi display
					int screenX, screenY, screenDepth;
					m_server->GetScreenInfo(screenX, screenY, screenDepth);
					// 1 , only one display, so always positive
					//primary display always have (0,0) as corner
					if (origin.singleDisplay)
					{
						unsigned long x = (msg.pe.x * 65535) / (screenX - 1);
						unsigned long y = (msg.pe.y * 65535) / (screenY - 1);
						// Do the pointer event
						if (preciseWheel) {
							INPUT evt{};
							evt.type = INPUT_MOUSE;
							evt.mi.dx = x;
							evt.mi.dy = y;
							evt.mi.dwFlags = flags;
							evt.mi.mouseData = wheel_movement;
							evt.mi.dwExtraInfo = m_server->SendExtraMouse() ? DWEXTRA_VNC_REMOTE : 0;
							::SendInput(1, &evt, sizeof(evt));
						}
						else
							::mouse_event(flags, (DWORD)x, (DWORD)y, wheel_movement, m_server->SendExtraMouse() ? DWEXTRA_VNC_REMOTE : 0);
						//							vnclog.Print(LL_INTINFO, VNCLOG("########mouse_event :%i %i \n"),x,y);
					}
					else
					{//second or spanned
						if (m_client->Sendinput.isValid() || preciseWheel)
						{
							INPUT evt{};
							evt.type = INPUT_MOUSE;
							int xx = msg.pe.x - GetSystemMetrics(SM_XVIRTUALSCREEN) + origin.x;
							int yy = msg.pe.y - GetSystemMetrics(SM_YVIRTUALSCREEN) + origin.y;
							evt.mi.dx = (xx * 65535) / (GetSystemMetrics(SM_CXVIRTUALSCREEN) - 1);
							evt.mi.dy = (yy * 65535) / (GetSystemMetrics(SM_CYVIRTUALSCREEN) - 1);
							evt.mi.dwFlags = flags | MOUSEEVENTF_VIRTUALDESK;
							evt.mi.dwExtraInfo = m_server->SendExtraMouse() ? DWEXTRA_VNC_REMOTE : 0;
							evt.mi.mouseData = wheel_movement;
							evt.mi.time = 0;
							if (m_client->Sendinput.isValid())
								(*m_client->Sendinput)(1, &evt, sizeof(evt));
							else
								::SendInput(1, &evt, sizeof(evt));
						}
						else
						{
							POINT cursorPos; GetCursorPos(&cursorPos);
							ULONG oldSpeed = 0, newSpeed = 10;
							ULONG mouseInfo[3]{};
							if (flags & MOUSEEVENTF_MOVE)
							{
								flags &= ~MOUSEEVENTF_ABSOLUTE;
								SystemParametersInfo(SPI_GETMOUSE, 0, &mouseInfo, 0);
								SystemParametersInfo(SPI_GETMOUSESPEED, 0, &oldSpeed, 0);
								ULONG idealMouseInfo[] = { 10, 0, 0 };
								SystemParametersInfo(SPI_SETMOUSESPEED, 0, &newSpeed, 0);
								SystemParametersInfo(SPI_SETMOUSE, 0, &idealMouseInfo, 0);
							}
							::mouse_event(flags, msg.pe.x + origin.x - cursorPos.x, msg.pe.y + origin.y - cursorPos.y, wheel_movement, m_server->SendExtraMouse() ? DWEXTRA_VNC_REMOTE : 0);
							if (flags & MOUSEEVENTF_MOVE)
							{
								SystemParametersInfo(SPI_SETMOUSE, 0, &mouseInfo, 0);
								SystemParametersInfo(SPI_SETMOUSESPEED, 0, &oldSpeed, 0);
							}
						}
					}
					// Save the old position
					m_client->m_ptrevent = msg.pe;

					// Why do we grap the screen after any inch a mouse move
					// Removing it doesn't seems to have any missing update
					m_client->TriggerUpdate();
				}
			}
			else if (preciseWheel) {
				m_client->cl_connected = FALSE;
			}
			break;
		}

		case rfbClientCutText:
			// Read the rest of the message:
			if (m_socket->ReadExact(((char*)&msg) + nTO, sz_rfbClientCutTextMsg - nTO))
			{
				// Allocate storage for the text
				// adzm - 2010-07 - Extended clipboard
				int length = Swap32IfLE(msg.cct.length);
				// View-only clients may not write to the server clipboard.
				// The message body is still read and discarded below so the
				// protocol stays in sync.
				const bool fViewOnly = (!m_client->m_keyboardenabled || !m_client->m_pointerenabled);
				if (length > 104857600) // 100 MBytes max
					break;
				if (length < 0 && m_client->m_clipboard.settings.m_bSupportsEx) {
					if (length < -ExtendedClipboardDataMessage::maxPayload || length > -sz_rfbExtendedClipboardData) {
						m_client->cl_connected = FALSE;
						break;
					}
					length = -length;
					ExtendedClipboardDataMessage extendedClipboardDataMessage;

					extendedClipboardDataMessage.EnsureBufferLength(length, false);

					// Read in the data
					if (!m_socket->ReadExact((char*)extendedClipboardDataMessage.GetBuffer(), length)) {
						break;
					}

					if (!extendedClipboardDataMessage.SetReceivedLength(length)) {
						m_client->cl_connected = FALSE;
						break;
					}
					DWORD action = extendedClipboardDataMessage.GetFlags() & clipActionMask;

					// clipCaps may be combined with other actions
					if (action & clipCaps) {
						action = clipCaps;
					}

					switch (action) {
					case clipCaps:
						{
							std::lock_guard l(m_client->GetUpdateLock());
							m_client->m_clipboard.settings.HandleCapsPacket(extendedClipboardDataMessage);
							m_client->m_clipboard.m_hasExtendedCRC = false;
							m_client->m_clipboard.ResetTransferState();
						}
						break;
					case clipProvide:
						if (!fViewOnly)
							m_server->UpdateLocalClipTextEx(extendedClipboardDataMessage, m_client);
						break;
					case clipRequest:
					case clipPeek:
					{
						ClipboardData clipboardData;

						// only need an owner window when setting clipboard data -- by using NULL we can rely on fewer locks
						if (clipboardData.Load(NULL, true)) {
							m_client->UpdateClipTextEx(clipboardData, extendedClipboardDataMessage.GetFlags());
						}
					}
					break;
					case clipNotify:	// request formats permitted by local automatic-transfer policy
						{
							if (fViewOnly)
								break;
							std::lock_guard l(m_client->GetUpdateLock());
							m_client->m_clipboard.m_notifiedRemoteFormats = extendedClipboardDataMessage.GetFlags() & clipFormatMask;
							m_client->m_clipboard.m_requestedRemoteFormats = 0;
							CARD32 formats = m_client->m_clipboard.RequestFormats(m_client->m_clipboard.m_notifiedRemoteFormats, false);
							if (formats) {
								ExtendedClipboardDataMessage request;
								request.AddFlag(clipRequest | formats);
								rfbServerCutTextMsg header = {};
								header.type = rfbServerCutText;
								header.length = Swap32IfLE(-request.GetDataLength());
								if (!m_client->SendRFBMsgQueue(rfbServerCutText, (BYTE*)&header, sizeof(header)) ||
									!m_socket->SendExact((char*)request.GetData(), request.GetDataLength()))
									m_client->cl_connected = FALSE;
							}
						}
						break;
					default:
						// unsupported or not implemented
						break;
					}
				}
				else if (length >= 0) {
					char* winStr = NULL;
					{
						char* text = new char[length + 1];
						if (text == NULL)
							break;
						text[length] = 0;

						// Read in the text
						if (!m_socket->ReadExact(text, length)) {
							delete[] text;
							break;
						}

						int len = (int)strlen(text);
						winStr = new char[len * 2 + 1];

						int j = 0;
						for (int i = 0; i < len; i++)
						{
							if (text[i] == 10)
								winStr[j++] = 13;
							winStr[j++] = text[i];
						}
						winStr[j++] = 0;

						// Free the clip text we read
						delete[] text;
					}

					if (winStr != NULL) {
						// Convert ANSI to Unicode for m_strLastCutText (now std::wstring)
						int nWideLen = MultiByteToWideChar(CP_ACP, 0, winStr, -1, NULL, 0);
						if (nWideLen > 0) {
							wchar_t* wideStr = new wchar_t[nWideLen];
							MultiByteToWideChar(CP_ACP, 0, winStr, -1, wideStr, nWideLen);
							m_client->m_clipboard.m_strLastCutText = wideStr;
							delete[] wideStr;
						}
						// Get the server to update the local clipboard
						if (!fViewOnly)
							m_server->UpdateLocalClipText(winStr);

						// Free the transformed clip text
						delete[] winStr;
					}
				}
				else {
					break;
				}
			}
			break;

			// Modif sf@2002 - Scaling
			// Server Scaling Message received
		case rfbPalmVNCSetScaleFactor:
			if (m_server->AreThereMultipleViewers() == false)
				m_client->m_fPalmVNCScaling = true;
		case rfbSetScale: // Specific PalmVNC SetScaleFactor
			// need to be ignored if multiple viewers are running, else buffer change on the fly and one of the viewers crash.
		{
			// m_client->m_fPalmVNCScaling = false;
			// Read the rest of the message
			if (m_client->m_fPalmVNCScaling)
			{
				if (!m_socket->ReadExact(((char*)&msg) + nTO, sz_rfbPalmVNCSetScaleFactorMsg - nTO))
				{
					m_client->cl_connected = FALSE;
					break;
				}
			}
			else
			{
				if (!m_socket->ReadExact(((char*)&msg) + nTO, sz_rfbSetScaleMsg - nTO))
				{
					m_client->cl_connected = FALSE;
					break;
				}
			}
			if (m_server->AreThereMultipleViewers() == true) break;
			// Only accept reasonable scales...
			if (msg.ssc.scale < 1 || msg.ssc.scale > 9) break;
			m_client->m_nScale_viewer = msg.ssc.scale;
			m_client->m_nScale = msg.ssc.scale;
			{
				std::lock_guard l(m_client->GetUpdateLock());
				if (!m_client->m_encodemgr.m_buffer->SetScale(msg.ssc.scale))
				{
					m_client->cl_connected = FALSE;
					break;
				}

				m_client->fNewScale = true;
				m_client->m_encodemgr.m_buffer->m_desktop->m_cursorpos.br.x = m_client->m_encodemgr.m_buffer->m_desktop->m_cursorpos.br.x / msg.ssc.scale;
				m_client->m_encodemgr.m_buffer->m_desktop->m_cursorpos.br.y = m_client->m_encodemgr.m_buffer->m_desktop->m_cursorpos.br.y / msg.ssc.scale;
				m_client->m_encodemgr.m_buffer->m_desktop->m_cursorpos.tl.x = m_client->m_encodemgr.m_buffer->m_desktop->m_cursorpos.tl.x / msg.ssc.scale;
				m_client->m_encodemgr.m_buffer->m_desktop->m_cursorpos.tl.y = m_client->m_encodemgr.m_buffer->m_desktop->m_cursorpos.tl.y / msg.ssc.scale;
				InvalidateRect(NULL, NULL, TRUE);
				m_client->TriggerUpdateThread();
			}
		}
		break;

		// Set Server Input
		case rfbSetServerInput:
			if (!m_socket->ReadExact(((char*)&msg) + nTO, sz_rfbSetServerInputMsg - nTO))
			{
				m_client->cl_connected = FALSE;
				break;
			}

			vnclog.Print(LL_INTINFO, VNCLOG("rfbSetServerInput: inputs %s\n"), (msg.sim.status == 1) ? "disabled" : "enabled");
			// Only the client that holds the block can release it, also after its keyboard was disabled.
			if (msg.sim.status == 1 && m_client->m_keyboardenabled && !m_client->m_bClientHasBlockedInput)
			{
				if (m_client->m_encodemgr.m_buffer->m_desktop->TryAcquireBlock())
					m_client->m_bClientHasBlockedInput = true;
			}
			else if (msg.sim.status == 0 && m_client->m_bClientHasBlockedInput)
			{
				m_client->m_bClientHasBlockedInput = false;
				m_client->m_encodemgr.m_buffer->m_desktop->ReleaseBlock();
			}
			break;

		case rfbSetDesktopSize:
			if (!m_socket->ReadExact(((char*)&msg) + nTO, sz_rfbSetDesktopSizeMsg - nTO)) {
				m_client->cl_connected = FALSE;
				break;
			}
			// Consume the layout to keep the stream aligned.
			for (int i = 0; i < msg.sdm.numberOfScreens; ++i) {
				rfbExtDesktopScreen screen{};
				if (!m_socket->ReadExact(reinterpret_cast<char*>(&screen), sz_rfbExtDesktopScreen)) {
					m_client->cl_connected = FALSE;
					break;
				}
			}
			break;
			// Set Single Window
		case rfbSetMonitor:
			if (m_socket->ReadExact(((char*)&msg) + nTO, sz_rfbMonitorMsg - nTO))
			{
				m_client->m_encodemgr.m_buffer->m_desktop->SetMonitor(msg.mm.nbr);
			}
			break;
		case rfbSetSW:
			if (!m_socket->ReadExact(((char*)&msg) + nTO, sz_rfbSetSWMsg - nTO))
			{
				m_client->cl_connected = FALSE;
				break;
			}
			if (Swap16IfLE(msg.sw.x) < 5 && Swap16IfLE(msg.sw.y) < 5)
			{
				m_client->m_encodemgr.m_buffer->m_desktop->SetSW(1, 1);
				break;
			}
			m_client->m_encodemgr.m_buffer->m_desktop->SetSW(
				(Swap16IfLE(msg.sw.x) + m_client->monitor_Offsetx + m_client->m_ScreenOffsetx) * m_client->m_nScale,
				(Swap16IfLE(msg.sw.y) + m_client->monitor_Offsety + m_client->m_ScreenOffsety) * m_client->m_nScale);
			break;

		case rfbTextChat:
		{
			// Text chat is not supported; drop the message to keep the stream in sync.
			rfbTextChatMsg tcm;
			if (!m_socket->ReadExact(((char*)&tcm) + nTO, sz_rfbTextChatMsg - nTO)) {
				m_client->cl_connected = FALSE;
				break;
			}
			int len = (int)Swap32IfLE(tcm.length);
			if (len == (int)rfbTextChatOpen || len == (int)rfbTextChatClose || len == (int)rfbTextChatFinished)
				break;
			char text[4096];
			if (len < 0 || len > 16384) {
				m_client->cl_connected = FALSE;
				break;
			}
			while (len > 0) {
				int n = std::min(len, (int)sizeof(text));
				if (!m_socket->ReadExact(text, n)) {
					m_client->cl_connected = FALSE;
					break;
				}
				len -= n;
			}
			break;
		}

		case rfbFileTransfer:
		{
			rfbFileTransferMsg reply;
			if (!m_socket->ReadExact(((char*)&msg) + nTO, sz_rfbFileTransferMsg - nTO) ||
				!file_transfer_refusal::Refuse(msg.ft, reply)) {
				m_client->cl_connected = FALSE;
				break;
			}
			std::lock_guard l(m_client->GetUpdateLock());
			if (!m_socket->SendExact((char*)&reply, sz_rfbFileTransferMsg))
				m_client->cl_connected = FALSE;
			break;
		}

		default:
			// Unknown message, so fail!
			m_client->cl_connected = FALSE;
		}
	}

	if (fShutdownOrdered) {
		m_autoreconnectcounter_quit = true;
		//needed to give autoreconnect (max 100) to quit
		Sleep(200);
	}

	if (m_client->m_bClientHasBlockedInput)
	{
		m_client->m_bClientHasBlockedInput = false;
		m_client->m_encodemgr.m_buffer->m_desktop->ReleaseBlock();
	}
	m_client->m_encodemgr.m_buffer->m_desktop->UpdateNativeInputBlock(false);
	// Move into the thread's original desktop after releasing input.
	desktopSelector::SelectHDESK(home_desktop);
	if (input_desktop)
		if (!CloseDesktop(input_desktop))
			vnclog.Print(LL_INTERR, VNCLOG("failed to close desktop\n"));
	// Quit this thread. This will automatically delete the thread and the
	// associated client.
	vnclog.Print(LL_CLIENTS, VNCLOG("client disconnected : %s (%hd)\n"),
		m_client->GetClientNameName(),
		m_client->GetClientId());

	// Disable the protocol to ensure that the update thread
	// is not accessing the desktop and buffer objects
	// DEADLOCK ON EXIT SLow systems... IS this realy needed
	//m_client->DisableProtocol();

	// Finally, it's safe to kill the update thread here
	if (m_client->m_updatethread) {
		m_client->m_updatethread->Kill();
		m_client->m_updatethread->join();
		delete m_client->m_updatethread;
	}
	// Remove the client from the server
	// This may result in the desktop and buffer being destroyed
	// It also guarantees that the client will not be passed further
	// updates
	m_server->RemoveClient(m_client->GetClientId());

	if (!fShutdownOrdered) {
		if (m_client->m_Autoreconnect)
		{
			vnclog.Print(LL_INTERR, VNCLOG("PostAddNewClient II\n"));
			m_server->AutoReconnect(m_client->m_Autoreconnect);
			m_server->AutoReconnectPort(m_AutoReconnectPort);
			m_server->AutoReconnectAdr(m_szAutoReconnectAdr);
			m_server->AutoReconnectId(m_szAutoReconnectId);
			if (settings->getIPV6())
				postHelper::PostAddNewClient4(1111, 1111);
			else
				postHelper::PostAddNewClient(1111, 1111);
		}
	}
}

// The vncClient itself

// adzm - 2010-07 - Extended clipboard
vncClient::vncClient() : m_clipboard(ClipboardSettings::defaultServerCaps), Sendinput("USER32", "SendInput")
{
	vnclog.Print(LL_INTINFO, VNCLOG("vncClient() executing...\n"));

	m_socket = NULL;
	m_client_name_name = NULL;
	m_client_name_address = NULL;

	// Initialise mouse fields
	m_mousemoved = FALSE;
	m_ptrevent.buttonMask = 0;
	m_ptrevent.x = 0;
	m_ptrevent.y = 0;

	// Other misc flags
	m_thread_ClientThread = NULL;
	m_palettechanged = FALSE;

	// Initialise the two update stores
	m_updatethread = NULL;
	m_update_tracker.init(this);

	// adzm - 2010-07 - Extended clipboard
	//m_clipboard_text = 0;

	// IMPORTANT: Initially, client is not protocol-ready.
	m_disable_protocol = 1;

	//SINGLE WINDOW
	m_use_NewSWSize = FALSE;
	monitor_Offsetx = 0;
	monitor_Offsety = 0;
	m_ScreenOffsetx = 0;
	m_ScreenOffsety = 0;

	// sf@2002
	fNewScale = false;
	m_fPalmVNCScaling = false;

	// CURSOR HANDLING
	m_cursor_update_pending = FALSE;
	m_cursor_update_sent = FALSE;
	// nyama/marscha - PointerPos
	m_use_PointerPos = FALSE;
	m_cursor_pos_changed = FALSE;
	m_cursor_pos.x = 0;
	m_cursor_pos.y = 0;

	//cachestats
	totalraw = 0;

	m_pRawCacheZipBuf = NULL;
	m_nRawCacheZipBufSize = 0;
	m_pCacheZipBuf = NULL;
	m_nCacheZipBufSize = 0;

	m_IsLoopback = false;
	cl_connected = true;
	m_NewSWUpdateWaiting = false;
	client_settings_passed = false;
	initialCapture_done = false;
	m_wants_ServerStateUpdates = false;
	m_bClientHasBlockedInput = false;
	m_wants_KeepAlive = false;
	m_session_supported = false;
	m_supportsHighResolutionWheel = false;
	m_NewSWDesktop = 0;
	NewsizeW = 0;
	NewsizeH = 0;

	// adzm 2009-07-05
	m_szRepeaterID = NULL; // as in, not using
	m_szHost = NULL;
	m_hostPort = 0;
	m_initial_update = false;
	m_nScale_viewer = 1;
	nr_incr_rgn_empty = 0;
	sendingUpdate = false;
	has_mouse = false;
	ask_mouse = false;
	simulateCursor = NULL;
	forceBlacklist = false;
	authAttempted = false;
}

vncClient::~vncClient()
{
	cl_connected = false;
	vnclog.Print(LL_INTINFO, VNCLOG("~vncClient() executing...\n"));

	// We now know the thread is dead, so we can clean up
	if (m_client_name_address != NULL) {
		free(m_client_name_address);
		m_client_name_address = NULL;
	}
	
	if (m_client_name_name != NULL) {
		free(m_client_name_name);
		m_client_name_name = NULL;
	}

	// If we have a socket then kill it
	if (m_socket != NULL)
	{
		vnclog.Print(LL_INTINFO, VNCLOG("deleting socket\n"));

		delete m_socket;
		m_socket = NULL;
	}
	if (m_pRawCacheZipBuf != NULL)
	{
		delete[] m_pRawCacheZipBuf;
		m_pRawCacheZipBuf = NULL;
	}
	if (m_pCacheZipBuf != NULL)
	{
		delete[] m_pCacheZipBuf;
		m_pCacheZipBuf = NULL;
	}

	//thos give sometimes errors, hlogfile is already removed at this point
	//vnclog.Print(LL_INTINFO, VNCLOG("cached %d \n"),totalraw);

	// A client whose thread never started is deleted under the clients lock, and the
	// ID_CLOSE handler needs that lock. It also had no session to end.
	if (m_thread_ClientThread != NULL && (settings->getScExit() || (settings->RunningFromExternalServiceRdp())) && !fShutdownOrdered) // if fShutdownOrdered, hwnd may not be valid
	{
		//adzm 2009-06-20 - if we are SC, only exit if no other viewers are connected!
		// (since multiple viewers is now allowed with the new DSM plugin)
		// adzm 2009-08-02
		// adzm 2010-08 - stay alive if we have an UnauthClientCount as well, since another connection may be pending
		if ((m_server == NULL) || (m_server && m_server->AuthClientCount() == 0 && m_server->UnauthClientCount() == 0)) {
			// We want that the server exit when the viewer exit
			//adzm 2010-02-10 - Finds the appropriate VNC window for this process
			HWND hwnd = postHelper::FindWinVNCWindow(true);
			if (hwnd) SendMessage(hwnd, WM_COMMAND, ID_CLOSE, 0);
		}
	}

	// adzm 2009-07-05
	if (m_szRepeaterID) {
		free(m_szRepeaterID);
	}
	// adzm 2009-08-02
	if (m_szHost) {
		free(m_szHost);
	}
	if (m_updatethread) {
		m_updatethread->Kill();
		m_updatethread->join();
		delete m_updatethread;
	}

	int counter = 0;
	while (m_updatethread != NULL)
	{
		char			szText[256];
		sprintf_s(szText, " m_updatethread != NULL \n");
		OutputDebugString(szText);
		Sleep(100);
		counter++;
		if (counter == 30) break;
	}
	if (simulateCursor)
		delete simulateCursor;
}

// Init
BOOL
vncClient::Init(vncServer* server,
	VSocket* socket,
	BOOL auth,
	BOOL shared,
	vncClientId newid)
{
	// Save the server id;
	m_server = server;

	// Save the socket
	m_socket = socket;

	// Save the name of the connecting client
	char* name = m_socket->GetPeerName(true);
	if (name != NULL)
		m_client_name_name = _strdup(name);
	else
		m_client_name_name = _strdup("<unknown>");

	char* address = m_socket->GetPeerName(false);
	if (address != NULL)
		m_client_name_address = _strdup(address);
	else
		m_client_name_address = _strdup("<unknown>");

	// Save the client id
	m_id = newid;

	// Spawn the child thread here
	m_thread_ClientThread = new vncClientThread;
	if (!m_thread_ClientThread->Init(this, m_server, m_socket, auth, shared)) {
		delete m_thread_ClientThread;
		m_thread_ClientThread = NULL;
		return FALSE;
	}
	return TRUE;
}

void
vncClient::Kill(bool deleted)
{
	// Close the socket
	vnclog.Print(LL_INTERR, VNCLOG("client Kill() called"));
	if (m_socket != NULL)
		m_socket->Close();
	if (deleted)
		m_thread_ClientThread->m_deleted = true;
}

// Client manipulation functions for use by the server
void
vncClient::SetBuffer(vncBuffer* buffer)
{
	// Until authenticated, the client object has no access
	// to the screen buffer. This means that there only need
	// be a buffer when there's at least one authenticated client.
	m_encodemgr.SetBuffer(buffer);
}

//helper to trigger update
bool
vncClient::NotifyUpdate(rfbFramebufferUpdateRequestMsg fur)
{
	std::lock_guard l(GetUpdateLock());
	rfb::Rect update;
	m_ScaledScreen = m_encodemgr.m_buffer->GetViewerSize();
	rfb::Region2D update_rgn;

	if (!fur.incremental) {
		update.tl.x = (m_ScaledScreen.tl.x + monitor_Offsetx) * m_nScale;
		update.tl.y = (m_ScaledScreen.tl.y + monitor_Offsety) * m_nScale;
		update.br.x = update.tl.x + (m_ScaledScreen.br.x - m_ScaledScreen.tl.x) * m_nScale;
		update.br.y = update.tl.y + (m_ScaledScreen.br.y - m_ScaledScreen.tl.y) * m_nScale;
		update_rgn = update;
		if (update_rgn.is_empty())
			return false;
		m_update_tracker.add_changed(update_rgn);
		m_encodemgr.m_buffer->m_desktop->UpdateFullScreen();
	}
	else {
		update.tl.x = (Swap16IfLE(fur.x) + monitor_Offsetx) * m_nScale;
		update.tl.y = (Swap16IfLE(fur.y) + monitor_Offsety) * m_nScale;
		update.br.x = update.tl.x + Swap16IfLE(fur.w) * m_nScale;
		update.br.y = update.tl.y + Swap16IfLE(fur.h) * m_nScale;
		// Verify max size, scaled changed on server while not pushed to viewer
		if (update.tl.x < (int)((m_ScaledScreen.tl.x + monitor_Offsetx) * m_nScale))
			update.tl.x = (m_ScaledScreen.tl.x + monitor_Offsetx) * m_nScale;
		if (update.tl.y < (int)((m_ScaledScreen.tl.y + monitor_Offsety) * m_nScale))
			update.tl.y = (m_ScaledScreen.tl.y + monitor_Offsety) * m_nScale;
		if (update.br.x > (int)(update.tl.x + (m_ScaledScreen.br.x - m_ScaledScreen.tl.x) * m_nScale))
			update.br.x = update.tl.x + (m_ScaledScreen.br.x - m_ScaledScreen.tl.x) * m_nScale;
		if (update.br.y > (int)(update.tl.y + (m_ScaledScreen.br.y - m_ScaledScreen.tl.y) * m_nScale))
			update.br.y = update.tl.y + (m_ScaledScreen.br.y - m_ScaledScreen.tl.y) * m_nScale;
		update_rgn = update;
		if (update_rgn.is_empty())
			return false;
	}
/*#ifdef _DEBUG
	OutputDevMessage("Update Rect %i %i %i %i", update.tl.x, update.tl.y, update.br.x - update.tl.x, update.br.y - update.tl.y);
	OutputDevMessage("++++++ rfbFramebufferUpdateRequestMsg");
#endif*/
	m_incr_rgn.assign_union(update_rgn);

	// Kick the update thread (and create it if not there already)
	TriggerUpdate();
	TriggerUpdateThread();
/*#ifdef _DEBUG
	static DWORD sNotifyLastCopy = GetTickCount();
	DWORD now = GetTickCount();;
	OutputDevMessage("%4d", now - sNotifyLastCopy);
	sNotifyLastCopy = now;
#endif*/
	return TRUE;
}

void
vncClient::TriggerUpdateThread()
{
	// ALWAYS lock the client UpdateLock before calling this!
	// RealVNC 336
	// Check that this client has an update thread

	if (!m_updatethread)
	{
		m_updatethread = new vncClientUpdateThread;
		if (!m_updatethread->Init(this)) {
			delete m_updatethread;
			Kill();
		}
	}
	if (m_updatethread)
		m_updatethread->Trigger();
}

void
vncClient::UpdateMouse()
{
	RECT testrect{};
	testrect.top = m_encodemgr.m_buffer->m_desktop->m_Cliprect.tl.y + m_ScreenOffsety + monitor_Offsety;
	testrect.bottom = m_encodemgr.m_buffer->m_desktop->m_Cliprect.br.y + m_ScreenOffsety + monitor_Offsety;
	testrect.left = m_encodemgr.m_buffer->m_desktop->m_Cliprect.tl.x + m_ScreenOffsetx + monitor_Offsetx;
	testrect.right = m_encodemgr.m_buffer->m_desktop->m_Cliprect.br.x + m_ScreenOffsetx + monitor_Offsetx;

	//vnclog.Print(LL_INTINFO, VNCLOG("UpdateMouse sx %d sy %d mx %d my %d\n"), m_ScreenOffsetx, m_ScreenOffsety, monitor_Offsetx, monitor_Offsety);
	//vnclog.Print(LL_INTINFO, VNCLOG("UpdateMouse Rect %d %d %d %d\n"), testrect.left, testrect.top, testrect.right, testrect.bottom);

	POINT cursorPos;
	GetCursorPos(&cursorPos);
	if (!PtInRect(&testrect, cursorPos))
	{
		//vnclog.Print(LL_INTINFO, VNCLOG("UpdateMouse !PtInRect %d %d\n"), cursorPos.x, cursorPos.y);
		return;
	}

	if (!m_mousemoved && !m_cursor_update_sent) {
		std::lock_guard l(GetUpdateLock());
		m_mousemoved = TRUE;
	}
	// nyama/marscha - PointerPos
	// PointerPos code doesn take in account prim/secundary display
	// offset needed
	if (m_use_PointerPos && !m_cursor_pos_changed) {
		POINT cursorPos;
		GetCursorPos(&cursorPos);
		cursorPos.x = cursorPos.x - (m_ScreenOffsetx + monitor_Offsetx);
		cursorPos.y = cursorPos.y - (m_ScreenOffsety + monitor_Offsety);
		//vnclog.Print(LL_INTINFO, VNCLOG("UpdateMouse m_cursor_pos(%d, %d), new(%d, %d)\n"),
		//    m_cursor_pos.x, m_cursor_pos.y, cursorPos.x, cursorPos.y);
		if (cursorPos.x != m_cursor_pos.x || cursorPos.y != m_cursor_pos.y) {
			// This movement isn't by this client, but generated locally or by other client.
			// Send it to this client.
			std::lock_guard l(GetUpdateLock());
			m_cursor_pos.x = cursorPos.x;
			m_cursor_pos.y = cursorPos.y;
			m_cursor_pos_changed = TRUE;
			TriggerUpdateThread();
		}
	}
}

// adzm - 2010-07 - Extended clipboard
/*
void
vncClient::UpdateClipText(const char* text)
{
	//This is already locked in the vncdesktopsynk
	if (m_clipboard_text) {
		free(m_clipboard_text);
		m_clipboard_text = 0;
	}
	m_clipboard_text = _strdup(text);
	TriggerUpdateThread();
}
*/

void vncClient::AcceptClipboardData(const ClipboardData& data)
{
	std::lock_guard l(GetUpdateLock());
	m_clipboard.AcceptRemoteData(data);
}

// adzm - 2010-07 - Extended clipboard
void
vncClient::UpdateClipTextEx(ClipboardData& clipboardData, CARD32 overrideFlags)
{
	//This is already locked in the vncdesktopsynk
	//But it's just a critical section, doesn't matter how often you lock it in the same thread
	//as long as it is unlocked the same number of times.
	std::lock_guard l(GetUpdateLock());
	if (m_clipboard.UpdateClipTextEx(clipboardData, overrideFlags)) {
		TriggerUpdateThread();
	}
}

void
vncClient::UpdateCursorShape()
{
	TriggerUpdateThread();
}

void
vncClient::UpdatePalette()
{
	m_palettechanged = TRUE;
}

void
vncClient::UpdateLocalFormat(bool lock)
{
	if (lock) DisableProtocol();
	else DisableProtocol_no_mutex();
	vnclog.Print(LL_INTERR, VNCLOG("updating local pixel format\n"));
	m_encodemgr.SetServerFormat();
	if (lock) EnableProtocol();
	else EnableProtocol_no_mutex();
}

BOOL
vncClient::SetNewSWSize(long w, long h, BOOL Desktop)
{
	if (!m_use_NewSWSize) return FALSE;
	DisableProtocol_no_mutex();

	vnclog.Print(LL_INTERR, VNCLOG("updating local pixel format and buffer size\n"));
	m_encodemgr.SetServerFormat();
	m_palettechanged = TRUE;
	if (Desktop) m_encodemgr.SetEncoding(0, TRUE);//0=dummy
	m_NewSWUpdateWaiting = true;
	NewsizeW = w;
	NewsizeH = h;
	EnableProtocol_no_mutex();

	return TRUE;
}

// Functions used to set and retrieve the client settings
const char*
vncClient::GetClientNameName()
{
	return m_client_name_name;
}

const char*
vncClient::GetClientNameAddress()
{
	return m_client_name_address;
}

// Enabling and disabling clipboard/GFX updates
void
vncClient::DisableProtocol()
{
	BOOL disable = FALSE;
	{
		std::lock_guard l(GetUpdateLock());
		if (m_disable_protocol == 0)
			disable = TRUE;
		m_disable_protocol++;
		if (disable && m_updatethread)
			m_updatethread->EnableUpdates(FALSE);
	}
}

void
vncClient::EnableProtocol()
{
	{
		std::lock_guard l(GetUpdateLock());
		if (m_disable_protocol == 0) {
			vnclog.Print(LL_INTERR, VNCLOG("protocol enabled too many times!\n"));
			m_socket->Close();
			return;
		}
		m_disable_protocol--;
		if ((m_disable_protocol == 0) && m_updatethread)
			m_updatethread->EnableUpdates(TRUE);
	}
}

void
vncClient::DisableProtocol_no_mutex()
{
	BOOL disable = FALSE;
	{
		if (m_disable_protocol == 0)
			disable = TRUE;
		m_disable_protocol++;
		if (disable && m_updatethread)
			m_updatethread->EnableUpdates(FALSE);
	}
}

void
vncClient::EnableProtocol_no_mutex()
{
	{
		if (m_disable_protocol == 0) {
			vnclog.Print(LL_INTERR, VNCLOG("protocol enabled too many times!\n"));
			m_socket->Close();
			return;
		}
		m_disable_protocol--;
		if ((m_disable_protocol == 0) && m_updatethread)
			m_updatethread->EnableUpdates(TRUE);
	}
}

// Internal methods
//adzm 2010-09 - minimize packets. SendExact flushes the queue.
BOOL
vncClient::SendRFBMsgQueue(CARD8 type, BYTE* buffer, int buflen)
{
	// Set the message type
	((rfbServerToClientMsg*)buffer)->type = type;

	// Send the message
	if (!m_socket->SendExactQueue((char*)buffer, buflen))
	{
		vnclog.Print(LL_CONNERR, VNCLOG("failed to send RFB message to client\n"));

		m_socket->Close();
		return FALSE;
	}
	return TRUE;
}

BOOL
vncClient::SendUpdate(rfb::SimpleUpdateTracker& update)
{
	// If there is nothing to send then exit

	if (update.is_empty() && !m_cursor_update_pending && !m_NewSWUpdateWaiting && !m_cursor_pos_changed)
		return FALSE;

	// Get the update info from the tracker
	rfb::UpdateInfo update_info;
	update.get_update(update_info);
	update.clear();
	//Old update could be outsite the new bounding
	//We first make sure the new size is send to the client
	//The client ask a full update after screen_size change
	if (m_NewSWUpdateWaiting) {
		m_socket->ClearQueue();
		rfbFramebufferUpdateRectHeader hdr{};
		m_ScaledScreen = m_encodemgr.m_buffer->GetViewerSize();
		m_nScale = m_encodemgr.m_buffer->GetScale();
		hdr.r.x = 0;
		hdr.r.y = 0;
		hdr.r.w = Swap16IfLE(NewsizeW * m_nScale_viewer / m_nScale);
		hdr.r.h = Swap16IfLE(NewsizeH * m_nScale_viewer / m_nScale);
		hdr.encoding = Swap32IfLE(rfbEncodingNewFBSize);
		rfbFramebufferUpdateMsg header{};
		header.nRects = Swap16IfLE(1);
		//adzm 2010-09 - minimize packets. SendExact flushes the queue.
		SendRFBMsgQueue(rfbFramebufferUpdate, (BYTE*)&header, sz_rfbFramebufferUpdateMsg);
		m_socket->SendExact((char*)&hdr, sizeof(hdr));
		m_NewSWUpdateWaiting = false;
		return TRUE;
	}

	// Find out how many rectangles in total will be updated
	// This includes copyrects and changed rectangles split
	// up by codings such as CoRRE.
	int updates = 0;
	int numsubrects = 0;
	updates += (int)update_info.copied.size();
	if (m_encodemgr.IsCacheEnabled())
	{
		if (update_info.cached.size() > 5)
		{
			updates++;
		}
		else
		{
			updates += (int)update_info.cached.size();
			//vnclog.Print(LL_INTERR, "cached %d\n", updates);
		}
	}

	rfb::RectVector::const_iterator i;
	if (updates != 0xFFFF)
	{
		for (i = update_info.changed.begin(); i != update_info.changed.end(); i++)
		{
			// Tight specific (lastrect)
			numsubrects = m_encodemgr.GetNumCodedRects(*i);

			// Skip rest rectangles if an encoder will use LastRect extension.
			if (numsubrects == 0) {
				updates = 0xFFFF;
				break;
			}
			updates += numsubrects;
			//vnclog.Print(LL_INTERR, "changed %d\n", updates);
		}
	}

	// if no cache is supported by the other viewer
	// We need to send the cache as a normal update
	if (!m_encodemgr.IsCacheEnabled() && updates != 0xFFFF)
	{
		for (i = update_info.cached.begin(); i != update_info.cached.end(); i++)
		{
			// Tight specific (lastrect)
			numsubrects = m_encodemgr.GetNumCodedRects(*i);

			// Skip rest rectangles if an encoder will use LastRect extension.
			if (numsubrects == 0) {
				updates = 0xFFFF;
				//break;
			}
			else updates += numsubrects;
			//vnclog.Print(LL_INTERR, "cached2 %d\n", updates);
		}
	}

	//
	if (!m_encodemgr.IsXCursorSupported()) m_cursor_update_pending = false;
	// Tight specific (lastrect)
	if (updates != 0xFFFF)
	{
		// Tight - CURSOR HANDLING
		if (m_cursor_update_pending)
		{
			updates++;
		}
		// nyama/marscha - PointerPos
		if (m_cursor_pos_changed)
			updates++;
		if (updates == 0) return FALSE;
	}

	//	Sendtimer.start();

	std::lock_guard l(GetUpdateLock());
	// Otherwise, send <number of rectangles> header
	rfbFramebufferUpdateMsg header{};
	header.nRects = Swap16IfLE(updates);
	//adzm 2010-09 - minimize packets. SendExact flushes the queue.
	if (!SendRFBMsgQueue(rfbFramebufferUpdate, (BYTE*)&header, sz_rfbFramebufferUpdateMsg))
		return FALSE;

	// CURSOR HANDLING
	if (m_cursor_update_pending) {
		if (!SendCursorShapeUpdate())
			return FALSE;
	}
	// nyama/marscha - PointerPos
	if (m_cursor_pos_changed)
		if (!SendCursorPosUpdate())
			return FALSE;

	// Send the copyrect rectangles
	if (!update_info.copied.empty()) {
		rfb::Point to_src_delta = update_info.copy_delta.negate();
		for (i = update_info.copied.begin(); i != update_info.copied.end(); i++) {
			rfb::Point src = (*i).tl.translate(to_src_delta);
			if (!SendCopyRect(*i, src))
				return FALSE;
		}
	}

	if (m_encodemgr.IsCacheEnabled())
	{
		if (update_info.cached.size() > 5)
		{
			if (!SendCacheZip(update_info.cached))
				return FALSE;
		}
		else
		{
			if (!SendCacheRectangles(update_info.cached))
				return FALSE;
		}
	}
	else
	{
		if (!SendRectangles(update_info.cached))
			return FALSE;
	}

	if (!SendRectangles(update_info.changed))
		return FALSE;
	// Tight specific - Send LastRect marker if needed.
	if (updates == 0xFFFF)
	{
		m_encodemgr.LastRect(m_socket);
		if (!SendLastRect())
			return FALSE;
	}
	m_socket->ClearQueue();
	// vnclog.Print(LL_INTINFO, VNCLOG("Update cycle\n"));
	return TRUE;
}

// Send a set of rectangles
BOOL
vncClient::SendRectangles(const rfb::RectVector& rects)
{
	rfb::RectVector::const_iterator i;
	rfb::Rect rect;
	//int x,y;
	//int Blocksize=1920;
	//int BlocksizeX=1200;

	if (m_encodemgr.IsBulkRectEncoding()) {
		return m_encodemgr.EncodeBulkRects(rects, m_nScale, m_socket);
	}

	// Work through the list of rectangles, sending each one
	for (i = rects.begin(); i != rects.end(); i++) {
		rect.tl.x = (*i).tl.x;
		rect.br.x = (*i).br.x;
		rect.tl.y = (*i).tl.y;
		rect.br.y = (*i).br.y;
		/*#ifdef _DEBUG
					char			szText[256];

						sprintf_s(szText,"SendRectangles  %i %i %i %i \n",rect.tl.x,
						rect.tl.y,
						rect.br.x,
						rect.br.y);
						OutputDebugString(szText);
		#endif*/

		/*if (m_encodemgr.ultra2_encoder_in_use)
		{
			if ((rect.br.x-rect.tl.x) * (rect.br.y-rect.tl.y) > Blocksize*BlocksizeX )
			{
			for (y = rect.tl.y; y < rect.br.y; y += Blocksize)
			{
				int blockbottom = std::min(y + Blocksize, rect.br.y);
				for (x = rect.tl.x; x < rect.br.x; x += BlocksizeX)
					{
					   int blockright = std::min(x+BlocksizeX, rect.br.x);
					   rfb::Rect tilerect;
					   tilerect.tl.x=x;
					   tilerect.br.x=blockright;
					   tilerect.tl.y=y;
					   tilerect.br.y=blockbottom;
					   if (!SendRectangle(tilerect)) return FALSE;
					}
			}
			}
			else
			{
				if (!SendRectangle(rect)) return FALSE;
			}
		}
		else*/
		{
			if (!SendRectangle(*i)) return FALSE;
		}
	}
	return TRUE;
}

// Tell the encoder to send a single rectangle
BOOL
vncClient::SendRectangle(const rfb::Rect& rect)
{
	// Get the buffer to encode the rectangle
	// Modif sf@2002 - Scaling
	rfb::Rect ScaledRect;
	ScaledRect.tl.y = rect.tl.y / m_nScale;
	ScaledRect.br.y = rect.br.y / m_nScale;
	ScaledRect.tl.x = rect.tl.x / m_nScale;
	ScaledRect.br.x = rect.br.x / m_nScale;
	/*#ifdef _DEBUG
	char			szText[256];
	sprintf_s(szText,"++++++++++++++++++++++++++++++++++++++++++++++REct1 %i %i %i %i  \n",rect.tl.x,rect.br.x,rect.tl.y,rect.br.y);
	OutputDebugString(szText);
	#endif*/

	//	Totalsend+=(ScaledRect.br.x-ScaledRect.tl.x)*(ScaledRect.br.y-ScaledRect.tl.y);

	UINT bytes = m_encodemgr.EncodeRect(ScaledRect, m_socket);

	// if (bytes == 0) return false; // From realvnc337. No! Causes viewer disconnections/

	// Send the encoded data
	return m_socket->SendExactQueue((char*)(m_encodemgr.GetClientBuffer()), bytes);
}

// Send a single CopyRect message
BOOL
vncClient::SendCopyRect(const rfb::Rect& dest, const rfb::Point& source)
{
	// Create the message header
	// Modif sf@2002 - Scaling
	rfbFramebufferUpdateRectHeader copyrecthdr{};
	copyrecthdr.r.x = Swap16IfLE((dest.tl.x - monitor_Offsetx) / m_nScale);
	copyrecthdr.r.y = Swap16IfLE((dest.tl.y - monitor_Offsety) / m_nScale);
	copyrecthdr.r.w = Swap16IfLE((dest.br.x - dest.tl.x) / m_nScale);
	copyrecthdr.r.h = Swap16IfLE((dest.br.y - dest.tl.y) / m_nScale);
	copyrecthdr.encoding = Swap32IfLE(rfbEncodingCopyRect);

	// Create the CopyRect-specific section
	rfbCopyRect copyrectbody{};
	copyrectbody.srcX = Swap16IfLE((source.x - monitor_Offsetx) / m_nScale);
	copyrectbody.srcY = Swap16IfLE((source.y - monitor_Offsety) / m_nScale);

	// Now send the message;
	if (!m_socket->SendExactQueue((char*)&copyrecthdr, sizeof(copyrecthdr)))
		return FALSE;
	if (!m_socket->SendExactQueue((char*)&copyrectbody, sizeof(copyrectbody)))
		return FALSE;

	return TRUE;
}

// Send the encoder-generated palette to the client
// This function only returns FALSE if the SendExact fails - any other
// error is coped with internally...
BOOL
vncClient::SendPalette()
{
	rfbSetColourMapEntriesMsg setcmap{};
	RGBQUAD* rgbquad;
	UINT ncolours = 256;

	// Reserve space for the colour data
	rgbquad = new RGBQUAD[ncolours];
	if (rgbquad == NULL)
		return TRUE;

	// Get the data
	if (!m_encodemgr.GetPalette(rgbquad, ncolours))
	{
		delete[] rgbquad;
		return TRUE;
	}

	// Compose the message
	setcmap.type = rfbSetColourMapEntries;
	setcmap.firstColour = Swap16IfLE(0);
	setcmap.nColours = Swap16IfLE(ncolours);

	//adzm 2010-09 - minimize packets. SendExact flushes the queue.
	if (!m_socket->SendExactQueue((char*)&setcmap, sz_rfbSetColourMapEntriesMsg))
	{
		delete[] rgbquad;
		return FALSE;
	}

	// Now send the actual colour data...
	for (UINT i = 0; i < ncolours; i++)
	{
		struct _PIXELDATA {
			CARD16 r, g, b;
		} pixeldata{};

		pixeldata.r = Swap16IfLE(((CARD16)rgbquad[i].rgbRed) << 8);
		pixeldata.g = Swap16IfLE(((CARD16)rgbquad[i].rgbGreen) << 8);
		pixeldata.b = Swap16IfLE(((CARD16)rgbquad[i].rgbBlue) << 8);

		//adzm 2010-09 - minimize packets. SendExact flushes the queue.
		if (!m_socket->SendExactQueue((char*)&pixeldata, sizeof(pixeldata)))
		{
			delete[] rgbquad;
			return FALSE;
		}
	}

	// Delete the rgbquad data
	delete[] rgbquad;

	//adzm 2010-09 - minimize packets. SendExact flushes the queue.
	m_socket->ClearQueue();

	return TRUE;
}

void
vncClient::SetBufferOffset(int x, int y)
{
	monitor_Offsetx = x;
	monitor_Offsety = y;
	m_encodemgr.SetBufferOffset(x, y);
}

void
vncClient::SetScreenOffset(int x, int y, bool single_display)
{
	std::lock_guard<std::mutex> lock(m_pointerOriginLock);
	if (x != m_ScreenOffsetx || y != m_ScreenOffsety)
		m_pointerOriginChanged = true;
	m_ScreenOffsetx = x;
	m_ScreenOffsety = y;
	m_single_display = single_display;
}

vncClient::PointerOrigin
vncClient::TakePointerOrigin()
{
	std::lock_guard<std::mutex> lock(m_pointerOriginLock);
	PointerOrigin origin{ m_ScreenOffsetx, m_ScreenOffsety, m_single_display != 0, m_pointerOriginChanged };
	m_pointerOriginChanged = false;
	return origin;
}

void
vncClient::InitialUpdate(bool value)
{
	m_initial_update = value;
}

void
vncClient::InitialCaptureDone()
{
	std::lock_guard l(GetUpdateLock());
	if (initialCapture_done)
		return;
	initialCapture_done = true;
	// The update thread may already hold the first update and sleep on an empty
	// tracker; a static screen would never wake it, so queue the request again
	if (!m_incr_rgn.is_empty())
		m_update_tracker.add_changed(m_incr_rgn);
}

// CACHE RDV
// Send a set of rectangles
BOOL
vncClient::SendCacheRectangles(const rfb::RectVector& rects)
{
	//	rfb::Rect rect;
	rfb::RectVector::const_iterator i;

	if (rects.size() == 0) return TRUE;
	vnclog.Print(LL_INTINFO, VNCLOG("******** Sending %d Cache Rects \r\n"), (int)rects.size());

	// Work through the list of rectangles, sending each one
	for (i = rects.begin(); i != rects.end(); i++)
	{
		if (!SendCacheRect(*i))
			return FALSE;
	}

	return TRUE;
}

// Tell the encoder to send a single rectangle
BOOL
vncClient::SendCacheRect(const rfb::Rect& dest)
{
	// Create the message header
	// Modif rdv@2002 - v1.1.x - Application Resize
	// Modif sf@2002 - Scaling
	rfbFramebufferUpdateRectHeader cacherecthdr{};
	cacherecthdr.r.x = Swap16IfLE((dest.tl.x - monitor_Offsetx) / m_nScale);
	cacherecthdr.r.y = Swap16IfLE((dest.tl.y - monitor_Offsety) / m_nScale);
	cacherecthdr.r.w = Swap16IfLE((dest.br.x - dest.tl.x) / m_nScale);
	cacherecthdr.r.h = Swap16IfLE((dest.br.y - dest.tl.y) / m_nScale);
	cacherecthdr.encoding = Swap32IfLE(rfbEncodingCache);

	totalraw += (dest.br.x - dest.tl.x) * (dest.br.y - dest.tl.y) * 32 / 8; // 32-bit test
	// Create the CopyRect-specific section
	rfbCacheRect cacherectbody{};
	cacherectbody.special = Swap16IfLE(9999); //not used dummy

	// Now send the message;
	if (!m_socket->SendExactQueue((char*)&cacherecthdr, sizeof(cacherecthdr)))
		return FALSE;
	if (!m_socket->SendExactQueue((char*)&cacherectbody, sizeof(cacherectbody)))
		return FALSE;
	return TRUE;
}

BOOL
vncClient::SendCursorShapeUpdate()
{
	m_cursor_update_pending = FALSE;

	if (!m_encodemgr.SendCursorShape(m_socket)) {
		m_cursor_update_sent = FALSE;
		return m_encodemgr.SendEmptyCursorShape(m_socket);
	}

	m_cursor_update_sent = TRUE;
	return TRUE;
}

BOOL
vncClient::SendCursorPosUpdate()
{
	m_cursor_pos_changed = FALSE;

	rfbFramebufferUpdateRectHeader hdr{};
	hdr.r.x = Swap16IfLE(m_cursor_pos.x);
	hdr.r.y = Swap16IfLE(m_cursor_pos.y);
	hdr.r.w = 0;
	hdr.r.h = 0;
	hdr.encoding = Swap32IfLE(rfbEncodingPointerPos);

	if (!m_socket->SendExactQueue((char*)&hdr, sizeof(hdr)))
		return FALSE;

	return TRUE;
}

// Tight specific - Send LastRect marker indicating that there are no more rectangles to send
BOOL
vncClient::SendLastRect()
{
	// Create the message header
	rfbFramebufferUpdateRectHeader hdr{};
	hdr.r.x = 0;
	hdr.r.y = 0;
	hdr.r.w = 0;
	hdr.r.h = 0;
	hdr.encoding = Swap32IfLE(rfbEncodingLastRect);

	// Now send the message;
	if (!m_socket->SendExactQueue((char*)&hdr, sizeof(hdr)))
		return FALSE;

	return TRUE;
}

//
// sf@2002 - New cache rects transport - Uses Zlib
//
//
BOOL vncClient::SendCacheZip(const rfb::RectVector& rects)
{
	//int totalCompDataLen = 0;

	int nNbCacheRects = (int)rects.size();
	if (!nNbCacheRects) return true;
	unsigned long rawDataSize = nNbCacheRects * sz_rfbRectangle;
	unsigned long maxCompSize = (rawDataSize + (rawDataSize / 100) + 8);

	// Check RawCacheZipBuff
	// create a space big enough for the Zlib encoded cache rects list
	if (m_nRawCacheZipBufSize < rawDataSize)
	{
		if (m_pRawCacheZipBuf != NULL)
		{
			delete[] m_pRawCacheZipBuf;
			m_pRawCacheZipBuf = NULL;
		}
		m_pRawCacheZipBuf = new BYTE[rawDataSize + 1];
		if (m_pRawCacheZipBuf == NULL)
			return false;
		m_nRawCacheZipBufSize = rawDataSize;
	}

	// Copy all the cache rects coordinates into the RawCacheZip Buffer
	rfbRectangle theRect{};
	rfb::RectVector::const_iterator i;
	BYTE* p = m_pRawCacheZipBuf;
	for (i = rects.begin(); i != rects.end(); i++)
	{
		theRect.x = Swap16IfLE(((*i).tl.x - monitor_Offsetx) / m_nScale);
		theRect.y = Swap16IfLE(((*i).tl.y - monitor_Offsety) / m_nScale);
		theRect.w = Swap16IfLE(((*i).br.x - (*i).tl.x) / m_nScale);
		theRect.h = Swap16IfLE(((*i).br.y - (*i).tl.y) / m_nScale);
		memcpy(p, (BYTE*)&theRect, sz_rfbRectangle);
		p += sz_rfbRectangle;
	}

	// Create a space big enough for the Zlib encoded cache rects list
	if (m_nCacheZipBufSize < maxCompSize)
	{
		if (m_pCacheZipBuf != NULL)
		{
			delete[] m_pCacheZipBuf;
			m_pCacheZipBuf = NULL;
		}
		m_pCacheZipBuf = new BYTE[maxCompSize + 1000];
		if (m_pCacheZipBuf == NULL) return 0;
		m_nCacheZipBufSize = maxCompSize + 999;
	}

	int nRet = compress((unsigned char*)(m_pCacheZipBuf),
		(unsigned long*)&maxCompSize,
		(unsigned char*)m_pRawCacheZipBuf,
		rawDataSize
	);

	if (nRet != 0)
	{
		return false;
	}

	vnclog.Print(LL_INTINFO, VNCLOG("*** Sending CacheZip Rects=%d Size=%d (%d)\r\n"), nNbCacheRects, maxCompSize, nNbCacheRects * 14);

	// Send the Update Rect header
	rfbFramebufferUpdateRectHeader CacheRectsHeader{};
	CacheRectsHeader.r.x = Swap16IfLE(nNbCacheRects);
	CacheRectsHeader.r.y = 0;
	CacheRectsHeader.r.w = 0;
	CacheRectsHeader.r.h = 0;
	CacheRectsHeader.encoding = Swap32IfLE(rfbEncodingCacheZip);

	// Format the ZlibHeader
	rfbZlibHeader CacheZipHeader{};
	CacheZipHeader.nBytes = Swap32IfLE(maxCompSize);

	// Now send the message
	if (!m_socket->SendExactQueue((char*)&CacheRectsHeader, sizeof(CacheRectsHeader)))
		return FALSE;
	if (!m_socket->SendExactQueue((char*)&CacheZipHeader, sizeof(CacheZipHeader)))
		return FALSE;
	if (!m_socket->SendExactQueue((char*)m_pCacheZipBuf, maxCompSize))
		return FALSE;

	return TRUE;
}

//
//
//
void vncClient::EnableCache(BOOL enabled)
{
	m_encodemgr.EnableCache(enabled);
}

void vncClient::SetProtocolVersion(rfbProtocolVersionMsg* protocolMsg)
{
	if (protocolMsg != NULL) memcpy(ProtocolVersionMsg, protocolMsg, sz_rfbProtocolVersionMsg);
	else strcpy_s(ProtocolVersionMsg, "0.0.0.0");
}

void vncClient::Clear_Update_Tracker()
{
	m_update_tracker.clear();
}

void vncClient::TriggerUpdate()
{
	m_encodemgr.m_buffer->m_desktop->TriggerUpdate();
}

// 10 April 2008 jdp paquette@atnetsend.net
// This can crash as we can not send middle in an update...

void vncClient::RequestInputStateUpdate()
{
	m_want_update_state = true;
}

void vncClient::SendServerStateUpdate(CARD32 state, CARD32 value)
{
	if (m_wants_ServerStateUpdates && m_socket)
	{
		// send message to client
		rfbServerStateMsg rsmsg;
		memset(&rsmsg, 0, sizeof rsmsg);
		rsmsg.type = rfbServerState;
		rsmsg.state = Swap32IfLE(state);
		rsmsg.value = Swap32IfLE(value);

		std::lock_guard l(GetUpdateLock());
		m_socket->SendExact((char*)&rsmsg, sz_rfbServerStateMsg);
	}
}

void vncClient::SendMonitorInfo()
{
	rfbMonitorMsg mm;
	memset(&mm, 0, sizeof mm);
	mm.type = rfbMonitorInfo;
	mm.nbr = m_encodemgr.m_buffer->m_desktop->nr_monitors;
	std::lock_guard l(GetUpdateLock());
	m_socket->SendExact((char*)&mm, sz_rfbMonitorMsg);
}

void vncClient::SendKeepAlive()
{
	if (m_wants_KeepAlive && m_socket)
	{
		if (settings->getkeepAliveInterval() == 0)
			return;

		rfbKeepAliveMsg kp;
		memset(&kp, 0, sizeof kp);
		kp.type = rfbKeepAlive;
		std::lock_guard l(GetUpdateLock());
		m_socket->SendExact((char*)&kp, sz_rfbKeepAliveMsg);
	}
}

// adzm - 2010-07 - Extended clipboard
void vncClient::NotifyExtendedClipboardSupport()
{
	ExtendedClipboardDataMessage extendedDataMessage;
	m_clipboard.settings.PrepareCapsPacket(extendedDataMessage);

	rfbServerCutTextMsg msg;
	memset(&msg, 0, sizeof(rfbServerCutTextMsg));
	msg.type = rfbServerCutText;
	msg.length = Swap32IfLE(-extendedDataMessage.GetDataLength());

	//adzm 2010-09 - minimize packets. SendExact flushes the queue.
	std::lock_guard l(GetUpdateLock());
	m_socket->SendExactQueue((char*)&msg, sz_rfbServerCutTextMsg);
	m_socket->SendExact((char*)(extendedDataMessage.GetData()), extendedDataMessage.GetDataLength());
}

extern HINSTANCE	hAppInstance;
void vncClient::SetHasMouse(bool has_mouse)
{
	this->has_mouse = has_mouse;
	if (has_mouse) {
		if (simulateCursor)
			delete simulateCursor;
		simulateCursor = NULL;
	}
	else {
		simulateCursor = new SimulateCursor(hAppInstance);
	}
}
