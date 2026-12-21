// This file is part of UltraVNC
// https://github.com/ultravnc/UltraVNC
// https://uvnc.com/
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// SPDX-FileCopyrightText: Copyright (C) 2002-2025 UltraVNC Team Members. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999-2002 Vdacc-VNC & eSVNC Projects. All Rights Reserved.
//


#include <algorithm>
#include "common/branding.h"
#include "stdhdrs.h"
#include "common/inifile.h"
#include <cctype>
#include <cassert>
#include "UltraVNCService.h"
#include <winvnc/winvnc.h>
#include "SettingsManager.h"
#include <lmcons.h>
#include "credentials.h"
#include "common/win32_helpers.h"
//  We first use shellexecute with "runas"
//  This way we can use UAC and user/passwd
//	Runas is standard OS, so no security risk

HWND G_MENU_HWND = NULL;
char* MENU_CLASS_NAME = NXVNC_TRAY_CLASS;
bool allowMultipleInstances = false;
extern HINSTANCE	hInstResDLL;

namespace serviceHelpers {
	void Set_stop_service_as_admin() {
		char exe_file_name[MAX_PATH];
		GetModuleFileName(0, exe_file_name, MAX_PATH);

		SHELLEXECUTEINFO shExecInfo{};

		shExecInfo.cbSize = sizeof(SHELLEXECUTEINFO);
		shExecInfo.fMask = NULL;
		shExecInfo.hwnd = GetForegroundWindow();
		shExecInfo.lpVerb = "runas";
		shExecInfo.lpFile = exe_file_name;
		shExecInfo.lpParameters = winvncStopservice;
		shExecInfo.lpDirectory = NULL;
		shExecInfo.nShow = SW_SHOWNORMAL;
		shExecInfo.hInstApp = NULL;
		ShellExecuteEx(&shExecInfo);
	}

	static bool IsValidServiceName(const char* name) {
		for (const char* p = name; *p; ++p) {
			unsigned char c = static_cast<unsigned char>(*p);
			if (!(isalnum(c) || c == ' ' || c == '_' || c == '-' || c == '.'))
				return false;
		}
		return *name != '\0';
	}

	static void RunNetServiceCommand(const char* verb) {
		if (!IsValidServiceName(UltraVNCService::service_name))
			return;

		char szSystemDir[MAX_PATH];
		if (GetSystemDirectoryA(szSystemDir, MAX_PATH) == 0)
			return;

		char command[MAX_PATH + 64];
		_snprintf_s(command, sizeof command, _TRUNCATE, "\"%s\\net.exe\" %s \"%s\"",
			 szSystemDir, verb, UltraVNCService::service_name);
		WinExec(command, SW_HIDE);
	}

	void Real_stop_service() {
		RunNetServiceCommand("stop");
	}

	void Set_start_service_as_admin() {
		char exe_file_name[MAX_PATH];
		GetModuleFileName(0, exe_file_name, MAX_PATH);

		SHELLEXECUTEINFO shExecInfo{};

		shExecInfo.cbSize = sizeof(SHELLEXECUTEINFO);
		shExecInfo.fMask = NULL;
		shExecInfo.hwnd = GetForegroundWindow();
		shExecInfo.lpVerb = "runas";
		shExecInfo.lpFile = exe_file_name;
		shExecInfo.lpParameters = winvncStartservice;
		shExecInfo.lpDirectory = NULL;
		shExecInfo.nShow = SW_SHOWNORMAL;
		shExecInfo.hInstApp = NULL;
		ShellExecuteEx(&shExecInfo);
	}

	void Real_start_service() {
		RunNetServiceCommand("start");
	}

	void Set_install_service_as_admin() {
		char exe_file_name[MAX_PATH];
		GetModuleFileName(0, exe_file_name, MAX_PATH);

		SHELLEXECUTEINFO shExecInfo{};

		shExecInfo.cbSize = sizeof(SHELLEXECUTEINFO);
		shExecInfo.fMask = NULL;
		shExecInfo.hwnd = GetForegroundWindow();
		shExecInfo.lpVerb = "runas";
		shExecInfo.lpFile = exe_file_name;
		shExecInfo.lpParameters = winvncInstallService;
		shExecInfo.lpDirectory = NULL;
		shExecInfo.nShow = SW_SHOWNORMAL;
		shExecInfo.hInstApp = NULL;
		ShellExecuteEx(&shExecInfo);
	}

	void Set_uninstall_service_as_admin() {
		char exe_file_name[MAX_PATH];
		GetModuleFileName(0, exe_file_name, MAX_PATH);

		SHELLEXECUTEINFO shExecInfo{};

		shExecInfo.cbSize = sizeof(SHELLEXECUTEINFO);
		shExecInfo.fMask = NULL;
		shExecInfo.hwnd = GetForegroundWindow();
		shExecInfo.lpVerb = "runas";
		shExecInfo.lpFile = exe_file_name;
		shExecInfo.lpParameters = winvncUnInstallService;
		shExecInfo.lpDirectory = NULL;
		shExecInfo.nShow = SW_SHOWNORMAL;
		shExecInfo.hInstApp = NULL;
		ShellExecuteEx(&shExecInfo);
	}

	void make_upper(std::string& str)
	{
		// convert to uppercase
		std::transform(str.begin(), str.end(), str.begin(), toupper);//(int(*)(int))
	}

	//**************************************************************************
	// ExistServiceName() looks up service by application path. If found, the function
	// fills pszServiceName (must be at least 256+1 characters long).
	bool ExistServiceName(TCHAR* pszAppPath, TCHAR* pszServiceName)
	{
		// prepare given application path for matching against service list
		std::string appPath(pszAppPath);
		// convert to uppercase
		make_upper(appPath);

		// connect to serice control manager
		SC_HANDLE hManager = OpenSCManager(NULL, NULL, SC_MANAGER_ENUMERATE_SERVICE);
		if (!hManager)
			return false;

		DWORD dwBufferSize = 0;
		DWORD dwCount = 0;
		DWORD dwPosition = 0;
		bool bResult = false;

		// call EnumServicesStatus() the first time to receive services array size
		BOOL bOK = EnumServicesStatus(
			hManager,
			SERVICE_WIN32,
			SERVICE_STATE_ALL,
			NULL,
			0,
			&dwBufferSize,
			&dwCount,
			&dwPosition);
		if (!bOK && GetLastError() == ERROR_MORE_DATA)
		{
			// allocate space per results from the first call
			ENUM_SERVICE_STATUS* pServices = (ENUM_SERVICE_STATUS*) new UCHAR[dwBufferSize];
			if (pServices)
			{
				// call EnumServicesStatus() the second time to actually get the services array
				bOK = EnumServicesStatus(
					hManager,
					SERVICE_WIN32,
					SERVICE_STATE_ALL,
					pServices,
					dwBufferSize,
					&dwBufferSize,
					&dwCount,
					&dwPosition);
				if (bOK)
				{
					// iterate through all services returned by EnumServicesStatus()
					for (DWORD i = 0; i < dwCount && !bResult; i++)
					{
						// open service
						SC_HANDLE hService = OpenService(hManager,
							pServices[i].lpServiceName,
							GENERIC_READ);
						if (!hService)
							break;

						// call QueryServiceConfig() the first time to receive buffer size
						bOK = QueryServiceConfig(
							hService,
							NULL,
							0,
							&dwBufferSize);
						if (!bOK && GetLastError() == ERROR_INSUFFICIENT_BUFFER)
						{
							// allocate space per results from the first call
							QUERY_SERVICE_CONFIG* pServiceConfig = (QUERY_SERVICE_CONFIG*) new UCHAR[dwBufferSize];
							if (pServiceConfig)
							{
								// call EnumServicesStatus() the second time to actually get service config
								bOK = QueryServiceConfig(
									hService,
									pServiceConfig,
									dwBufferSize,
									&dwBufferSize);
								if (bOK)
								{
									// match given application name against executable path in the service config
									std::string servicePath(pServiceConfig->lpBinaryPathName);
									make_upper(servicePath);
									if (servicePath.find(appPath.c_str()) != -1)
									{
										bResult = true;
										strncpy_s(pszServiceName, 256, pServices[i].lpServiceName, 256);
										pszServiceName[255] = 0;
									}
								}

								delete[](UCHAR*) pServiceConfig;
							}
						}

						CloseServiceHandle(hService);
					}
				}

				delete[](UCHAR*) pServices;
			}
		}

		// disconnect from serice control manager
		CloseServiceHandle(hManager);

		return bResult;
	}
}

DWORD MessageBoxSecure(HWND hWnd, LPCTSTR lpText, LPCTSTR lpCaption, UINT uType)
{
	DWORD retunvalue = 0;
	if (settings->RunningFromExternalService())
	{
		HDESK desktop = NULL;
		HDESK old_desktop;
		desktop = OpenInputDesktop(0, FALSE, DESKTOP_CREATEMENU | DESKTOP_CREATEWINDOW | DESKTOP_ENUMERATE | DESKTOP_HOOKCONTROL | DESKTOP_WRITEOBJECTS | DESKTOP_READOBJECTS | DESKTOP_SWITCHDESKTOP | GENERIC_WRITE);
		old_desktop = GetThreadDesktop(GetCurrentThreadId());
		if (desktop && old_desktop && old_desktop != desktop)
		{
			SetThreadDesktop(desktop);
			if (uType & MB_SERVICE_NOTIFICATION) {
				retunvalue = MessageBox(hWnd, lpText, lpCaption, uType);
			}
			else if (uType & MB_YESNO) {
				BOOL bCheckboxChecked;
				retunvalue = helper::yesnoUVNCMessageBox(hInstResDLL, hWnd, (char*)lpCaption, (char*)lpText, "YES", "NO", "", bCheckboxChecked);

			}
			else {
				if (uType & MB_OK)
					uType &= ~MB_OK;
				retunvalue = helper::yesUVNCMessageBox(hInstResDLL, hWnd, (char*)lpText, (char*)lpCaption, uType);
			}

			SetThreadDesktop(old_desktop);
			CloseDesktop(desktop);
		}
		else retunvalue = 0;
	}
	else
	{
		if (uType & MB_SERVICE_NOTIFICATION) {
			retunvalue = MessageBox(hWnd, lpText, lpCaption, uType);
		}
		else if (uType & MB_YESNO) {
			BOOL bCheckboxChecked;
			retunvalue = helper::yesnoUVNCMessageBox(hInstResDLL, hWnd, (char*)lpCaption, (char*)lpText, "YES", "NO", "", bCheckboxChecked);

		}
		else {
			if (uType & MB_OK)
				uType &= ~MB_OK;
			retunvalue = helper::yesUVNCMessageBox(hInstResDLL, hWnd, (char*)lpText, (char*)lpCaption, uType);
		}
	}
	return retunvalue;
}

namespace desktopSelector {
	int closeHandlesAndReturn(HDESK threaddesktop, HDESK inputdesktop, int value) {
		if(threaddesktop)
			CloseDesktop(threaddesktop);
		if (inputdesktop)
			CloseDesktop(inputdesktop);
		return value;
	}
	int InputDesktopSelected() {
		// Get the input and thread desktops
		HDESK threaddesktop = GetThreadDesktop(GetCurrentThreadId());
		HDESK inputdesktop = OpenInputDesktop(0, FALSE,
			DESKTOP_CREATEMENU | DESKTOP_CREATEWINDOW |
			DESKTOP_ENUMERATE | DESKTOP_HOOKCONTROL |
			DESKTOP_WRITEOBJECTS | DESKTOP_READOBJECTS |
			DESKTOP_SWITCHDESKTOP);

		if (inputdesktop == NULL) {
			if (!settings->RunningFromExternalService())
				return closeHandlesAndReturn(threaddesktop, inputdesktop, 2); 			//Running as SC we want to keep the viewer open in case UAC or screensaver jump in
			DWORD lasterror;
			lasterror = GetLastError();
			if (lasterror == 170)
				return closeHandlesAndReturn(threaddesktop, inputdesktop, 1);
			if (lasterror == 624)
				return closeHandlesAndReturn(threaddesktop, inputdesktop, 1);
			return closeHandlesAndReturn(threaddesktop, inputdesktop, 0);
		}

		DWORD dummy;
		char threadname[256]{};
		char inputname[256]{};

		if (!GetUserObjectInformation(threaddesktop, UOI_NAME, &threadname, 256, &dummy)) {
			if (!settings->RunningFromExternalService())
				return closeHandlesAndReturn(threaddesktop, inputdesktop, 2);
			return closeHandlesAndReturn(threaddesktop, inputdesktop, 0);
		}
		assert(dummy <= 256);
		if (!GetUserObjectInformation(inputdesktop, UOI_NAME, &inputname, 256, &dummy)) {
			if (!settings->RunningFromExternalService())
				return closeHandlesAndReturn(threaddesktop, inputdesktop, 2);
			return closeHandlesAndReturn(threaddesktop, inputdesktop, 0);
		}
		assert(dummy <= 256);

		if (strcmp(threadname, inputname) != 0) {
			if (!settings->RunningFromExternalService())
				return closeHandlesAndReturn(threaddesktop, inputdesktop, 2);
			return closeHandlesAndReturn(threaddesktop, inputdesktop, 0);
		}
		return closeHandlesAndReturn(threaddesktop, inputdesktop, 1);
	}

	BOOL SelectHDESK(HDESK new_desktop) {
		HDESK old_desktop = GetThreadDesktop(GetCurrentThreadId());

		DWORD dummy;
		char new_name[256]{};

		if (!GetUserObjectInformation(new_desktop, UOI_NAME, &new_name, 256, &dummy)) {
			vnclog.Print(LL_INTERR, VNCLOG("!GetUserObjectInformation \n"));
			return FALSE;
		}

		vnclog.Print(LL_INTERR, VNCLOG("SelectHDESK to %s (%x) from %x\n"), new_name, new_desktop, old_desktop);

		// Switch the desktop
		if (!SetThreadDesktop(new_desktop)) {
			vnclog.Print(LL_INTERR, VNCLOG("SelectHDESK:!SetThreadDesktop \n"));
			return FALSE;
		}
		return TRUE;
	}

	BOOL SelectDesktop(char* name, HDESK* new_desktop) {
		HDESK desktop;
		vnclog.Print(LL_INTERR, VNCLOG("SelectDesktop \n"));
		if (name != NULL)
		{
			vnclog.Print(LL_INTERR, VNCLOG("OpenInputdesktop2 named\n"));
			// Attempt to open the named desktop
			desktop = OpenDesktop(name, 0, FALSE,
				DESKTOP_CREATEMENU | DESKTOP_CREATEWINDOW |
				DESKTOP_ENUMERATE | DESKTOP_HOOKCONTROL |
				DESKTOP_WRITEOBJECTS | DESKTOP_READOBJECTS |
				DESKTOP_SWITCHDESKTOP | GENERIC_WRITE);
		}
		else
		{
			vnclog.Print(LL_INTERR, VNCLOG("OpenInputdesktop2 NULL\n"));
			// No, so open the input desktop
			desktop = OpenInputDesktop(0, FALSE,
				DESKTOP_CREATEMENU | DESKTOP_CREATEWINDOW |
				DESKTOP_ENUMERATE | DESKTOP_HOOKCONTROL |
				DESKTOP_WRITEOBJECTS | DESKTOP_READOBJECTS |
				DESKTOP_SWITCHDESKTOP | GENERIC_WRITE);
		}

		// Did we succeed?
		if (desktop == NULL) {
			vnclog.Print(LL_INTERR, VNCLOG("OpenInputdesktop2 \n"));
			return FALSE;
		}
		else vnclog.Print(LL_INTERR, VNCLOG("OpenInputdesktop2 OK\n"));

		// Switch to the new desktop
		if (!SelectHDESK(desktop)) {
			// Failed to enter the new desktop, so free it!
			if (!CloseDesktop(desktop))
				vnclog.Print(LL_INTERR, VNCLOG("SelectDesktop failed to close desktop\n"));
			return FALSE;
		}

		if (new_desktop)
		{
			if (*new_desktop)
				CloseDesktop(*new_desktop);
			*new_desktop = desktop;
		}

		// We successfully switched desktops!
		return TRUE;
	}
}

namespace postHelper {
	HWND FindWinVNCWindow(bool bThisProcess) {
		// Locate the hidden UltraVNC Server menu window
		if (!bThisProcess) {
			// Find any window with the MENU_CLASS_NAME window class
			HWND returnvalue = FindWindow(MENU_CLASS_NAME, NULL);
			if (returnvalue == NULL) goto nullreturn;
			return returnvalue;
		}
		else {
			// Find one that matches the class and is the same process
			HWND hwndZ = NULL;
			HWND hwndServer = NULL;
			while (!hwndServer) {
				hwndServer = FindWindowEx(NULL, hwndZ, MENU_CLASS_NAME, NULL);

				if (hwndServer != NULL) {
					DWORD dwProcessId = 0;
					GetWindowThreadProcessId(hwndServer, &dwProcessId);

					if (dwProcessId == GetCurrentProcessId()) {
						return hwndServer;
					}
					else {
						hwndZ = hwndServer;
						hwndServer = NULL;
					}
				}
				else {
					goto nullreturn;
				}
			}
		}

	nullreturn:
		return G_MENU_HWND;
	}
}

namespace processHelper {
	DWORD GetExplorerLogonPid()
	{
		char alternate_shell[129];
		strcpy_s(alternate_shell, "");
		strcpy_s(alternate_shell, settings->getAlternateShell());
		DWORD dwSessionId;
		DWORD dwExplorerLogonPid = 0;
		PROCESSENTRY32 procEntry{};
		dwSessionId = WTSGetActiveConsoleSessionId();
		if (GetSystemMetrics(SM_REMOTESESSION)) {
			DWORD dw = GetCurrentProcessId();
			DWORD pSessionId = 0xFFFFFFFF;
			ProcessIdToSessionId(dw, &pSessionId);
			dwSessionId = pSessionId;
		}

		HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
		if (hSnap == INVALID_HANDLE_VALUE) {
			return 0;
		}
		procEntry.dwSize = sizeof(PROCESSENTRY32);
		if (!Process32First(hSnap, &procEntry)) {
			CloseHandle(hSnap);
			return 0;
		}

		do {
			if ((_stricmp(procEntry.szExeFile, "explorer.exe") == 0) || (strlen(alternate_shell) != 0 && (_stricmp(procEntry.szExeFile, alternate_shell) == 0))) {
				DWORD dwExplorerSessId = 0;
				if (ProcessIdToSessionId(procEntry.th32ProcessID, &dwExplorerSessId)
					&& dwExplorerSessId == dwSessionId) {
					dwExplorerLogonPid = procEntry.th32ProcessID;
					break;
				}
			}
		} while (Process32Next(hSnap, &procEntry));
		CloseHandle(hSnap);
		return dwExplorerLogonPid;
	}

	bool GetConsoleUser(char* buffer, UINT size)
	{
		HANDLE hPToken = DesktopUsersToken::getInstance()->getDesktopUsersToken();
		if (hPToken == NULL) {
			strcpy_s(buffer, UNLEN + 1, "");
			return 0;
		}

		char aa[16384]{};
		// token user
		TOKEN_USER* ptu;
		DWORD needed;
		ptu = (TOKEN_USER*)aa;//malloc( 16384 );
		if (GetTokenInformation(hPToken, TokenUser, ptu, 16384, &needed))
		{
			char  DomainName[64];
			memset(DomainName, 0, sizeof(DomainName));
			DWORD DomainSize;
			DomainSize = sizeof(DomainName) - 1;
			SID_NAME_USE SidType;
			DWORD dwsize = size;
			LookupAccountSid(NULL, ptu->User.Sid, buffer, &dwsize, DomainName, &DomainSize, &SidType);
			//free(ptu);
			return 1;
		}
		//free(ptu);
		strcpy_s(buffer, UNLEN + 1, "");
		return 0;
	}

	BOOL GetCurrentUser(char* buffer, UINT size) // RealVNC 336 change
	{
		BOOL	g_impersonating_user = FALSE;
		// How to obtain the name of the current user depends upon the OS being used
		if (settings->RunningFromExternalService()) {
			// Get the current Window station
			g_impersonating_user = TRUE;

			HWINSTA station = GetProcessWindowStation();
			if (station == NULL)
				return FALSE;

			DWORD usersize;
			GetUserObjectInformation(station, UOI_USER_SID, NULL, 0, &usersize);

			// Check the required buffer size isn't zero
			if (usersize == 0) {
				// No user is logged in - ensure we're not impersonating anyone
				RevertToSelf();
				g_impersonating_user = FALSE;
				if (strlen("") >= size)
					return FALSE;
				strcpy_s(buffer, UNLEN + 1, "");
				return TRUE;
			}

			if (!g_impersonating_user) {
				if (strlen("") >= size)
					return FALSE;
				strcpy_s(buffer, UNLEN + 1, "");
				return TRUE;
			}
		}

		DWORD length = size;
		if (GetConsoleUser(buffer, size) == 0) {
			if (GetUserName(buffer, &length) == 0) {
				UINT error = GetLastError();
				if (error == ERROR_NOT_LOGGED_ON) {
					// No user logged on
					if (strlen("") >= size)
						return FALSE;
					strcpy_s(buffer, UNLEN + 1, "");
					return TRUE;
				}
				else {
					// Genuine error...
					vnclog.Print(LL_INTERR, VNCLOG("GetUsername error %d\n"), GetLastError());
					return FALSE;
				}
			}
		}
		return TRUE;
	}

	BOOL CurrentUser(char* buffer, UINT size)
	{
		// Attempt to get the current user
		BOOL result = GetCurrentUser(buffer, size);

		// If no user is logged in, and we're not running as an external service
		if (result && (strcmp(buffer, "") == 0) && !settings->RunningFromExternalService()) {
			// Ensure buffer has enough space for "Default" + null terminator
			if (size >= sizeof("Default")) {
				strncpy_s(buffer, size, "Default", _TRUNCATE);  // Set buffer to "Default" safely
			}
		}

		return result;
	}
	DWORD GetCurrentConsoleSessionID()
	{
		return WTSGetActiveConsoleSessionId();
	}

	BOOL IsWSLocked()
	{
		bool bLocked = false;

		// Original code does not work if running as a service... apparently no access to the desktop.
		// Alternative is to check for a running LogonUI.exe (if present, system is either not logged in or locked)
		// Only check LogonUI.exe in the same session as the current process to avoid false positives from:
		// - other RDP sessions showing their login screen
		// - Hyper-V Enhanced Session which keeps LogonUI.exe alive in the VM session
		DWORD mySessionId = 0;
		ProcessIdToSessionId(GetCurrentProcessId(), &mySessionId);

		HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);

		PROCESSENTRY32W procentry{};
		procentry.dwSize = sizeof(procentry);

		if (Process32FirstW(hSnap, &procentry)) {
			do {
				if (!_wcsicmp(procentry.szExeFile, L"LogonUI.exe")) {
					DWORD loguiSessionId = 0;
					if (ProcessIdToSessionId(procentry.th32ProcessID, &loguiSessionId)
						&& loguiSessionId == mySessionId) {
						bLocked = true;
						break;
					}
				}
			} while (Process32NextW(hSnap, &procentry));
		}
		CloseHandle(hSnap);
		return bLocked;
	}
}
