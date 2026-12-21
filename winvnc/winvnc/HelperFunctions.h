// This file is part of UltraVNC
// https://github.com/ultravnc/UltraVNC
// https://uvnc.com/
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// SPDX-FileCopyrightText: Copyright (C) 2002-2025 UltraVNC Team Members. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999-2002 Vdacc-VNC & eSVNC Projects. All Rights Reserved.
//


#if (!defined(_HELPERFUNCTIONS))
#define _HELPERFUNCTIONS

#pragma once

#include <tlhelp32.h>
#include <string>

#define MSGFLT_ADD		1

extern HWND G_MENU_HWND;
extern char* MENU_CLASS_NAME;
extern bool allowMultipleInstances;


namespace postHelper {
	HWND FindWinVNCWindow(bool bThisProcess);
}

namespace processHelper {
	BOOL CurrentUser(char* buffer, UINT size);
	DWORD GetExplorerLogonPid();
	DWORD GetCurrentConsoleSessionID();
	BOOL IsWSLocked();
}

namespace desktopSelector {
	int InputDesktopSelected();
	BOOL SelectHDESK(HDESK new_desktop);
	BOOL SelectDesktop(char* name, HDESK* new_desktop);
}

namespace serviceHelpers {
	//bool ExistServiceName(TCHAR* pszAppPath, TCHAR* pszServiceName);
	void make_upper(std::string& str);
	void Set_uninstall_service_as_admin();
	void Set_install_service_as_admin();
	void Real_start_service();
	void Set_start_service_as_admin();
	void Real_stop_service();
	void Set_stop_service_as_admin();
}

DWORD MessageBoxSecure(HWND hWnd, LPCTSTR lpText, LPCTSTR lpCaption, UINT uType);

#endif
