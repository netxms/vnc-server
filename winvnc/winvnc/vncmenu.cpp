// This file is part of UltraVNC
// https://github.com/ultravnc/UltraVNC
// https://uvnc.com/
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// SPDX-FileCopyrightText: Copyright (C) 2002-2025 UltraVNC Team Members. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999-2002 Vdacc-VNC & eSVNC Projects. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 2002 RealVNC Ltd. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999 AT&T Laboratories Cambridge. All Rights Reserved.


// vncMenu


#include "stdhdrs.h"
#include "common/branding.h"
#include "winvnc.h"
#include <lmcons.h>
#include <wininet.h>
#include <shlobj.h>
#include <userenv.h>

// Header

#include "vncmenu.h"
#include "HideDesktop.h"
#include "common/win32_helpers.h"
#include "vncOSVersion.h"
#include "SettingsManager.h"
#include "dwmapi.h"
#include "Localization.h"

#include <WtsApi32.h>

// [v1.0.2-jp1 fix] Load resouce from dll
extern HINSTANCE	hInstResDLL;

extern bool	fShutdownOrdered;

static BOOL AeroWasEnabled = FALSE;

BOOL pfnDwmEnableCompositiond = FALSE;
static inline VOID DisableAero(VOID)
{
	if (!(SUCCEEDED(DwmIsCompositionEnabled(&pfnDwmEnableCompositiond))))
		return;

	if (SUCCEEDED(DwmEnableComposition(FALSE))) {
		AeroWasEnabled = pfnDwmEnableCompositiond;
	}
}

static inline VOID ResetAero(VOID)
{
	vnclog.Print(LL_INTINFO, VNCLOG("Reset %i \n"), AeroWasEnabled);
	if (AeroWasEnabled)
	{
		DwmEnableComposition(AeroWasEnabled);
	}
}

// adzm - 2010-07 - Disable more effects or font smoothing
static bool IsUserDesktop()
{
	//only kill wallpaper if desktop is user desktop
	HDESK desktop = GetThreadDesktop(GetCurrentThreadId());
	DWORD dummy;
	char new_name[256]{};
	if (GetUserObjectInformation(desktop, UOI_NAME, &new_name, 256, &dummy))
	{
		if (strcmp(new_name, "Default") == 0) {
			return true;
		}
	}

	return false;
}

// adzm - 2010-07 - Disable more effects or font smoothing
static void KillWallpaper()
{
	HideDesktop();
}

static void RestoreWallpaper()
{
	RestoreDesktop();
}

// adzm - 2010-07 - Disable more effects or font smoothing
static void KillEffects()
{
	DisableEffects();
}

// adzm - 2010-07 - Disable more effects or font smoothing
static void RestoreEffects()
{
	EnableEffects();
}

// adzm - 2010-07 - Disable more effects or font smoothing
static void KillFontSmoothing()
{
	DisableFontSmoothing();
}

// adzm - 2010-07 - Disable more effects or font smoothing
static void RestoreFontSmoothing()
{
	EnableFontSmoothing();
}

// Implementation

vncMenu::vncMenu(vncServer* server)
{
	vnclog.Print(LL_INTERR, VNCLOG("vncmenu(server)\n"));

	m_server = server;
	processHelper::CurrentUser((char*)&m_username, sizeof(m_username));

	WNDCLASSEX wndclass{};
	wndclass.cbSize = sizeof(wndclass);
	wndclass.lpfnWndProc = vncMenu::WndProc;
	wndclass.hInstance = hAppInstance;
	wndclass.lpszClassName = MENU_CLASS_NAME;
	RegisterClassEx(&wndclass);

	// Top-level, not HWND_MESSAGE: FindWindow and the end-session broadcasts must reach it.
	m_hwnd = CreateWindow(MENU_CLASS_NAME, MENU_CLASS_NAME, WS_OVERLAPPEDWINDOW,
		CW_USEDEFAULT, CW_USEDEFAULT, 200, 200, NULL, NULL, hAppInstance, NULL);
	G_MENU_HWND = m_hwnd;
	if (m_hwnd == NULL)
	{
		PostQuitMessage(0);
		return;
	}

	helper::SafeSetWindowUserData(m_hwnd, (LONG_PTR)this);

	// Subscribe before listening: the client handlers react to these notifications.
	server->AddNotify(m_hwnd);
	server->ApplyStartupSettings();

	SetTimer(m_hwnd, 1, 5000, NULL);
}

vncMenu::~vncMenu()
{
	KillTimer(m_hwnd, 1);
	vnclog.Print(LL_INTERR, VNCLOG("vncmenu killed\n"));

	m_server->RemNotify(m_hwnd);
	if (G_MENU_HWND == m_hwnd)
		G_MENU_HWND = NULL;

	if (settings->getRemoveWallpaper())
		RestoreWallpaper();
	// adzm - 2010-07 - Disable more effects or font smoothing
	if (settings->getRemoveEffects())
		RestoreEffects();
	if (settings->getRemoveFontSmoothing())
		RestoreFontSmoothing();
	if (settings->getRemoveWallpaper())
		ResetAero();
}

// sf@2007
void vncMenu::Shutdown(bool kill_client)
{
	vnclog.Print(LL_INTERR, VNCLOG("vncMenu::Shutdown: Close menu - Disconnect all - Shutdown server\n"));
	SendMessage(m_hwnd, WM_CLOSE, 0, 0);
	if (kill_client) m_server->KillAuthClients();
	G_MENU_HWND = NULL;
}
char newuser[UNLEN + 1];
// Process window messages
LRESULT CALLBACK vncMenu::WndProc(HWND hwnd, UINT iMsg, WPARAM wParam, LPARAM lParam)
{
	// This is a static method, so we don't know which instantiation we're
	// dealing with. We use Allen Hadden's (ahadden@taratec.com) suggestion
	// from a newsgroup to get the pseudo-this.
	vncMenu* _this = helper::SafeGetWindowUserData<vncMenu>(hwnd);
	//	Beep(100,10);
	//	vnclog.Print(LL_INTINFO, VNCLOG("iMsg 0x%x \n"),iMsg);

	switch (iMsg) {
	case WM_TIMER:
		if (wParam == 1) {
			_this->updateUser(hwnd);
		}
		else if (wParam == 2) {
			if (settings->RunningFromExternalService() && settings->getRdpmode()) {
				fShutdownOrdered = TRUE;
				vnclog.Print(LL_INTINFO, VNCLOG("RdpMode auto 30s auto reset \n"));
				_this->m_server->KillAuthClients();
				PostMessage(hwnd, WM_CLOSE, 0, 0);
			}
		}
		break;

		// DEAL WITH NOTIFICATIONS FROM THE SERVER:
	case WM_SRV_CLIENT_AUTHENTICATED:
	case WM_SRV_CLIENT_DISCONNECT:
		if (_this->m_server->AuthClientCount() != 0) {
			// adzm - 2010-07 - Disable more effects or font smoothing
			if (IsUserDesktop()) {
				if (settings->getRemoveWallpaper())
					KillWallpaper();
				if (settings->getRemoveEffects())
					KillEffects();
				if (settings->getRemoveFontSmoothing())
					KillFontSmoothing();
			}
			if (settings->getRemoveWallpaper()) // Moved, redundant if //PGM @ Advantig
				DisableAero(); // Moved, redundant if //PGM @ Advantig
			VNC_OSVersion::getInstance()->SetAeroState();
			KillTimer(hwnd, 2);
		}
		else {
			if (settings->getRemoveWallpaper()) // Moved, redundant if //PGM @ Advantig
				ResetAero(); // Moved, redundant if //PGM @ Advantig
			if (settings->getRemoveWallpaper()) { // Added { //PGM @ Advantig
				Sleep(2000); // Added 2 second delay to help wallpaper restore //PGM @ Advantig
				RestoreWallpaper();
			} //PGM @ Advantig
			// adzm - 2010-07 - Disable more effects or font smoothing
			if (settings->getRemoveEffects()) {
				RestoreEffects();
			}
			if (settings->getRemoveFontSmoothing()) {
				RestoreFontSmoothing();
			}
			SetTimer(hwnd, 2, 30000, NULL);
		}
		return 0;

	case WM_COMMAND:
		switch (LOWORD(wParam)) {
		case ID_CLOSE:
		case ID_CLOSE_SILENT:
			fShutdownOrdered = TRUE;
			vnclog.Print(LL_INTINFO, VNCLOG("KillAuthClients() ID_CLOSE \n"));
			_this->m_server->KillAuthClients();
			PostMessage(hwnd, WM_CLOSE, 0, 0);
			break;
		}
		return 0;

	case WM_CLOSE:
		// tnatsni Wallpaper fix
		if (settings->getRemoveWallpaper())
			RestoreWallpaper();
		// adzm - 2010-07 - Disable more effects or font smoothing
		if (settings->getRemoveEffects())
			RestoreEffects();
		if (settings->getRemoveFontSmoothing())
			RestoreFontSmoothing();
		if (settings->getRemoveWallpaper())
			ResetAero();

		vnclog.Print(LL_INTERR, VNCLOG("vncMenu WM_CLOSE call - All cleanup done\n"));
		//Sleep(2000);
		DestroyWindow(hwnd);
		break;

	case WM_DESTROY:
		vnclog.Print(LL_INTINFO, VNCLOG("quitting from WM_DESTROY\n"));
		PostQuitMessage(0);
		return 0;

	case WM_QUERYENDSESSION:
	{
		//shutdown or reboot
		if ((lParam & ENDSESSION_LOGOFF) != ENDSESSION_LOGOFF) {
			fShutdownOrdered = TRUE;
			Sleep(1000);
			vnclog.Print(LL_INTERR, VNCLOG("SHUTDOWN OS detected\n"));
			vnclog.Print(LL_INTINFO, VNCLOG("KillAuthClients() ID_CLOSE \n"));
			_this->m_server->OS_Shutdown = true;
			_this->m_server->KillAuthClients();
			HANDLE hEndSessionEvent = OpenEvent(EVENT_MODIFY_STATE, FALSE, NXVNC_EVENT_END_SESSION);
			if (hEndSessionEvent != NULL) {
				SetEvent(hEndSessionEvent);
				CloseHandle(hEndSessionEvent);
			}
		}
	}
	return 1;

	case WM_ENDSESSION:
		fShutdownOrdered = TRUE;
		vnclog.Print(LL_INTERR, VNCLOG("WM_ENDSESSION\n"));
		DestroyWindow(hwnd);
		return 0;
	}

	// Message not recognised
	return DefWindowProc(hwnd, iMsg, wParam, lParam);
}

void vncMenu::updateUser(HWND hwnd)
{
	if (settings->RunningFromExternalService()) {
		strcpy_s(newuser, "");
		if (processHelper::CurrentUser((char*)&newuser, sizeof(newuser))) {
			// Check whether the user name has changed!
			if (_stricmp(newuser, m_username) != 0) {
				Sleep(1000);
				vnclog.Print(LL_INTINFO, VNCLOG("user name has changed\n"));
				// User has changed!
				strcpy_s(m_username, newuser);
				// Order impersonation thread killing
				PostQuitMessage(0);
			}
		}
	}
}
