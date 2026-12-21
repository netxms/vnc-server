// This file is part of UltraVNC
// https://github.com/ultravnc/UltraVNC
// https://uvnc.com/
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// SPDX-FileCopyrightText: Copyright (C) 2002-2025 UltraVNC Team Members. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999-2002 Vdacc-VNC & eSVNC Projects. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999 AT&T Laboratories Cambridge. All Rights Reserved.
//


// WinVNC.cpp

// 24/11/97		WEZ

// WinMain and main WndProc for the new version of UltraVNC Server
////////////////////////////
// System headers
#include "stdhdrs.h"
#include "common/branding.h"
#include <tchar.h>
#include "mmsystem.h"
////////////////////////////
// Custom headers
#include "vsocket.h"
#include "winvnc.h"
#include "vncserver.h"
#include "vncmenu.h"
#include "vncinsthandler.h"
#include "vncOSVersion.h"
#include <intrin.h>
#include "vncauth.h"
#include "cadthread.h"
#define LOCALIZATION_MESSAGES
#include "Localization.h" // Act : add localization on messages
#include "UltraVNCService.h"
#include "SettingsManager.h"
#include <commctrl.h>
#include "shlwapi.h"
#include <shlobj.h>
#include <fstream>
#include <direct.h>
#include <errno.h>
#include "ConfigPaths.h"
#include "PasswordTool.h"


// Application instance and name
HINSTANCE	hAppInstance;
const char	*szAppName = NXVNC_PRODUCT_NAME;
DWORD		mainthreadId;
char configFile[MAX_PATH] = { 0 };
int configfileskip = 0;
char winvncFolder[MAX_PATH];

// sf@2007 - New shutdown order handling stuff (with uvnc_service)
bool			fShutdownOrdered = false;
static HANDLE		hShutdownEvent = NULL;
MMRESULT			mmRes;

void WRITETOLOG(char *szText, int size, DWORD *byteswritten, void *);


// [v1.0.2-jp1 fix] Load resouce from dll
HINSTANCE	hInstResDLL;


extern bool PreConnect;
// UltraVNC Server winvnc.exe will also be used for helper exe
// This allow us to minimize the number of seperate exe
bool
Myinit(HINSTANCE hInstance)
{
	setbuf(stderr, 0);

	// Note: Language DLL and localization already loaded early in WinMain

#ifdef _DEBUG
	{
		// Get current flag
		int tmpFlag = _CrtSetDbgFlag( _CRTDBG_REPORT_FLAG );

		// Turn on leak-checking bit
		tmpFlag |= _CRTDBG_LEAK_CHECK_DF;

		// Set flag to the new value
		_CrtSetDbgFlag( tmpFlag );
	}
#endif

	// Save the application instance and main thread id
	hAppInstance = hInstance;
	mainthreadId = GetCurrentThreadId();

	// Initialise the VSocket system
	VSocketSystem socksys;
	if (!socksys.Initialised())
	{
		MessageBoxSecure(NULL, sz_ID_FAILED_INIT, szAppName, MB_OK);
		return 0;
	}
	vncSetMachineKey();
	return 1;
}

bool return2(bool value)
{
	if (SettingsManager::getInstance())
		delete SettingsManager::getInstance();
	return value;
}

bool extractConfig(char* szCmdLine)
{
	size_t i = 0;
	while (szCmdLine[i] != '\0') {
		if (strncmp(&szCmdLine[i], winvncConfig, strlen(winvncConfig)) == 0) {
			i += strlen(winvncConfig); // Skip the -config part
			// Skip any leading spaces
			while (szCmdLine[i] == ' ') {
				i++;
				configfileskip++;
			}

			size_t pathLength = 0; // Variable to store the path length

			// Check if the value is quoted
			if (szCmdLine[i] == '"') {
				i++; // Skip the opening quote
				configfileskip++;
				const char* start = &szCmdLine[i];
				const char* end = strchr(start, '"'); // Find the closing quote
				if (end) {
					pathLength = end - start; // Calculate the length of the path
					strncpy_s(configFile, MAX_PATH, start, pathLength); // Copy the path into the char array
					configFile[pathLength] = '\0'; // Null-terminate the path
					i += pathLength + 1; // Move i past the closing quote
					configfileskip += pathLength + 1;
				}
			}
			else {
				// Unquoted value
				const char* start = &szCmdLine[i];
				const char* end = strchr(start, ' '); // Find the next space
				if (end) {
					pathLength = end - start; // Calculate the length of the path
					strncpy_s(configFile, MAX_PATH, start, pathLength); // Copy the path into the char array
					configFile[pathLength] = '\0'; // Null-terminate the path
					i += pathLength; // Move i past the path
					configfileskip += pathLength;
				}
				else {
					// Path is the rest of the string
					strcpy_s(configFile, MAX_PATH, &szCmdLine[i]); // Copy the rest of the string into the path
					pathLength = strlen(&szCmdLine[i]);
					i += pathLength; // Move i past the path
					configfileskip += pathLength;
				}
			}
			break; // Exit the loop after processing -config
		}
		i++;
	}
	if (strlen(configFile) == 0) {
		ConfigLocation shared = GetConfigLocation(CSIDL_COMMON_APPDATA);
		if (shared.ini[0] == '\0') {
			vnclog.Print(LL_LOGSCREEN, "Cannot resolve the shared config path");
			return false;
		}
		if (!IsReadableFile(shared.ini) && !CreateSharedConfigFolder())
			vnclog.Print(LL_LOGSCREEN, "Warning: Failed to create config folder: %s (error %lu)", shared.folder, GetLastError());
		strcpy_s(configFile, shared.ini);
	}
	return true;
}
	

// WinMain parses the command line and either calls the main App
// routine or, under NT, the main service routine.
int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, PSTR szCmdLine2, int iCmdShow)
{
	SetDllDirectory(TEXT(""));
	SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);

	typedef BOOL (WINAPI *pSetProcessMitigationPolicy_t)(PROCESS_MITIGATION_POLICY, PVOID, SIZE_T);
	HMODULE hKernel32 = GetModuleHandleA("kernel32.dll");
	if (hKernel32) {
		pSetProcessMitigationPolicy_t pSetProcessMitigationPolicy = (pSetProcessMitigationPolicy_t)GetProcAddress(hKernel32, "SetProcessMitigationPolicy");
		if (pSetProcessMitigationPolicy) {
			PROCESS_MITIGATION_IMAGE_LOAD_POLICY policy = {};
			policy.PreferSystem32Images = 1;
			pSetProcessMitigationPolicy(ProcessImageLoadPolicy, &policy, sizeof(policy));
		}
	}
	DWORD modulePathLen = GetModuleFileName(NULL, winvncFolder, MAX_PATH);
	bool modulePathOk = modulePathLen != 0 && modulePathLen < MAX_PATH;
	if (modulePathOk)
	{
		char* p = strrchr(winvncFolder, '\\');
		if (p) *p = '\0';
	}

	// Installer helpers: exact tokens, case kept, an exit code and no settings singleton.
	if (__argc >= 2 && strcmp(__argv[1], winvncSetPasswd) == 0) {
		if (__argc > 3)
			return 1;
		return RunSetPasswd(__argc == 3 ? __argv[2] : NULL);
	}
	if (__argc >= 2 && strcmp(__argv[1], winvncSoftwarecad) == 0)
		return __argc == 2 && vncCad::Enable_softwareCAD() ? 0 : 1;

	settings = SettingsManager::getInstance();
	if (!extractConfig(szCmdLine2))
		return return2(1);

	// Load language DLL early - before any localization strings are used
	{
		char szCurrentDir_vnclangdll[MAX_PATH];
		char savedLanguage[16] = "en";  // Default to English
		
		// Try to read language from the config file (already determined by extractConfig)
		GetPrivateProfileStringA("admin", "Language", "en", savedLanguage, sizeof(savedLanguage), configFile);
		
		// Load appropriate language DLL based on saved preference
		hInstResDLL = hInstance;  // Default to English (embedded resources)
		
		if (_stricmp(savedLanguage, "en") != 0) {
			// Try to load language DLL from languages subfolder first
			sprintf_s(szCurrentDir_vnclangdll, "%s\\languages\\" NXVNC_LANG_DLL_PREFIX "%s.dll", winvncFolder, savedLanguage);
			HMODULE hLangDLL = LoadLibrary(szCurrentDir_vnclangdll);
			
			if (hLangDLL) {
				hInstResDLL = hLangDLL;
			} else {
				// Fallback: try root folder
				sprintf_s(szCurrentDir_vnclangdll, "%s\\" NXVNC_LANG_DLL_PREFIX "%s.dll", winvncFolder, savedLanguage);
				hLangDLL = LoadLibrary(szCurrentDir_vnclangdll);
				if (hLangDLL)
					hInstResDLL = hLangDLL;
			}
		}
		
		// Load all messages from resource file
		Load_Localization(hInstResDLL);
	}

	InitCommonControls();
	INITCOMMONCONTROLSEX icex;
	memset(&icex, 0x0, sizeof(INITCOMMONCONTROLSEX));
	icex.dwSize = sizeof(INITCOMMONCONTROLSEX);
	icex.dwICC = ICC_COOL_CLASSES;
	InitCommonControlsEx(&icex);
	try {
		if (VNC_OSVersion::getInstance()->OS_XP == true)
			MessageBoxSecure(NULL, sz_ID_WINDOWS_XP_SPECIAL_BUILD, sz_ID_WARNING_CAPTION, MB_ICONERROR);

		if (VNC_OSVersion::getInstance()->OS_NOTSUPPORTED == true)
		{
			MessageBoxSecure(NULL, sz_ID_ERROR_OS_NOT_SUPPORTED, sz_ID_UNSUPPORTED_OS_CAPTION, MB_ICONERROR);
			return return2(true);
		}
		// make vnc last service to stop
		SetProcessShutdownParameters(0x100, false);
		// handle dpi on aero
		HMODULE hUser32 = LoadLibraryEx(_T("user32.dll"), NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
		HMODULE hSHCore = LoadLibraryEx(_T("SHCore.dll"), NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);

		HRESULT(WINAPI * _SetProcessDpiAwareness)(DWORD value);
		_SetProcessDpiAwareness =
			(HRESULT(WINAPI*)(DWORD))GetProcAddress(hSHCore, "SetProcessDpiAwareness");
		if (_SetProcessDpiAwareness)
			_SetProcessDpiAwareness(2);
		else {
			BOOL(WINAPI * _SetProcessDPIAware)();
			_SetProcessDPIAware = (BOOL(WINAPI*)())GetProcAddress(hUser32, "SetProcessDPIAware");
			if (_SetProcessDPIAware)
				_SetProcessDPIAware();
		}
		if (hUser32)
			FreeLibrary(hUser32);
		if (hSHCore)
			FreeLibrary(hSHCore);
		settings->Initialize(configFile);
		setbuf(stderr, 0);

		// Note: Language DLL and localization already loaded early in WinMain

	#ifdef _DEBUG
		{
			// Get current flag
			int tmpFlag = _CrtSetDbgFlag(_CRTDBG_REPORT_FLAG);

			// Turn on leak-checking bit
			tmpFlag |= _CRTDBG_LEAK_CHECK_DF;

			// Set flag to the new value
			_CrtSetDbgFlag(tmpFlag);
		}
	#endif

		// Save the application instance and main thread id
		hAppInstance = hInstance;
		mainthreadId = GetCurrentThreadId();

		// Initialise the VSocket system
		VSocketSystem socksys;
		if (!socksys.Initialised())
		{
			MessageBoxSecure(NULL, sz_ID_FAILED_INIT, szAppName, MB_OK);
			return return2(0);
		}
		char* szCmdLine = szCmdLine2;
		// look up the current service name in the registry.
		//serviceHelpers::ExistServiceName(progname, UltraVNCService::service_name);

		// Make the command-line lowercase and parse it
		size_t i;
		for (i = 0; i < strlen(szCmdLine); i++)
		{
			szCmdLine[i] = tolower(szCmdLine[i]);
		}
		BOOL argfound = FALSE;
		for (i = 0; i < strlen(szCmdLine); i++)
		{
			if (szCmdLine[i] <= ' ')
				continue;
			argfound = TRUE;

			if (strncmp(&szCmdLine[i], winvncStopserviceHelper, strlen(winvncStopserviceHelper)) == 0)
			{
				Sleep(3000);
				serviceHelpers::Set_stop_service_as_admin();
				return return2(0);
			}

			if (strncmp(&szCmdLine[i], winvncKill, strlen(winvncKill)) == 0)
			{
				static HANDLE		hShutdownEventTmp;
				hShutdownEventTmp = OpenEvent(EVENT_ALL_ACCESS, FALSE, NXVNC_EVENT_SESSION);
				SetEvent(hShutdownEventTmp);
				CloseHandle(hShutdownEventTmp);

				//adzm 2010-02-10 - Finds the appropriate VNC window for any process. Sends this message to all of them!
				// do removed, loops forever with cpu 100
				HWND hservwnd = NULL;
				hservwnd = postHelper::FindWinVNCWindow(false);
				if (hservwnd != NULL)
				{
					PostMessage(hservwnd, WM_COMMAND, ID_CLOSE_SILENT, 0);
					PostMessage(hservwnd, WM_CLOSE, 0, 0);
				}
				return return2(0);
			}

			if (strncmp(&szCmdLine[i], winvncStartserviceHelper, strlen(winvncStartserviceHelper)) == 0)
			{
				Sleep(3000);
				serviceHelpers::Set_start_service_as_admin();
				return return2(0);
			}

			if (strncmp(&szCmdLine[i], winvncInstallServiceHelper, strlen(winvncInstallServiceHelper)) == 0)
			{
				//Sleeps are realy needed, else runas fails...
				Sleep(3000);
				serviceHelpers::Set_install_service_as_admin();
				return return2(0);
			}
			if (strncmp(&szCmdLine[i], winvncUnInstallServiceHelper, strlen(winvncUnInstallServiceHelper)) == 0)
			{
				Sleep(3000);
				serviceHelpers::Set_uninstall_service_as_admin();
				return return2(0);
			}
			if (strncmp(&szCmdLine[i], winvncSoftwarecadHelper, strlen(winvncSoftwarecadHelper)) == 0)
			{
				Sleep(3000);
				vncCad::Enable_softwareCAD_elevated();
				return return2(0);
			}
			if (strncmp(&szCmdLine[i], winvncdelSoftwarecadHelper, strlen(winvncdelSoftwarecadHelper)) == 0)
			{
				Sleep(3000);
				vncCad::delete_softwareCAD_elevated();
				return return2(0);
			}
			if (strncmp(&szCmdLine[i], winvncRebootSafeHelper, strlen(winvncRebootSafeHelper)) == 0)
			{
				Sleep(3000);
				UltraVNCService::Reboot_in_safemode_elevated();
				return return2(0);
			}

			if (strncmp(&szCmdLine[i], winvncRebootForceHelper, strlen(winvncRebootForceHelper)) == 0)
			{
				Sleep(3000);
				UltraVNCService::Reboot_with_force_reboot_elevated();
				return return2(0);
			}
			if (strncmp(&szCmdLine[i], winvncdelSoftwarecad, strlen(winvncdelSoftwarecad)) == 0)
			{
				vncCad::delete_softwareCAD();
				return return2(0);
			}

			if (strncmp(&szCmdLine[i], winvncRebootSafe, strlen(winvncRebootSafe)) == 0)
			{
				UltraVNCService::Reboot_in_safemode();
				return return2(0);
			}

			if (strncmp(&szCmdLine[i], winvncRebootForce, strlen(winvncRebootForce)) == 0)
			{
				UltraVNCService::Reboot_with_force_reboot();
				return return2(0);
			}

			if (strncmp(&szCmdLine[i], winvncStopservice, strlen(winvncStopservice)) == 0)
			{
				serviceHelpers::Real_stop_service();
				return return2(0);
			}

			if (strncmp(&szCmdLine[i], winvncStartservice, strlen(winvncStartservice)) == 0)
			{
				serviceHelpers::Real_start_service();
				return return2(0);
			}

			if (strncmp(&szCmdLine[i], winvncInstallDriver, strlen(winvncInstallDriver)) == 0) {
				// Consume the old switch before the "-install" prefix match.
				return return2(0);
			}

			if (strncmp(&szCmdLine[i], winvncInstallService, strlen(winvncInstallService)) == 0)
			{
				// rest of command line service name, if provided.
				char* pServiceName = &szCmdLine[i];
				// skip over command switch, find next whitepace
				while (*pServiceName && !isspace(*(unsigned char*)pServiceName))
					++pServiceName;

				// skip past whitespace to service name
				while (*pServiceName && isspace(*(unsigned char*)pServiceName))
					++pServiceName;

				// strip off any quotes
				if (*pServiceName && *pServiceName == '\"')
					++pServiceName;

				if (*pServiceName)
				{
					// look for trailing quote, if found, terminate the string there.
					char* pQuote = pServiceName;
					pQuote = strrchr(pServiceName, '\"');
					if (pQuote)
						*pQuote = 0;
				}
				// if a service name is supplied, and it differs except in case from
				// the default, use the supplied service name instead
				if (*pServiceName && (_strcmpi(pServiceName, UltraVNCService::service_name) != 0))
				{
					strncpy_s(UltraVNCService::service_name, 256, pServiceName, 256);
					UltraVNCService::service_name[255] = 0;
				}
				UltraVNCService::install_service();
				Sleep(2000);
				serviceHelpers::Real_start_service();
				return return2(0);
			}
			if (strncmp(&szCmdLine[i], winvncUnInstallService, strlen(winvncUnInstallService)) == 0)
			{
				// rest of command line service name, if provided.
				char* pServiceName = &szCmdLine[i];
				// skip over command switch, find next whitepace
				while (*pServiceName && !isspace(*(unsigned char*)pServiceName))
					++pServiceName;

				// skip past whitespace to service name
				while (*pServiceName && isspace(*(unsigned char*)pServiceName))
					++pServiceName;

				// strip off any quotes
				if (*pServiceName && *pServiceName == '\"')
					++pServiceName;

				if (*pServiceName)
				{
					// look for trailing quote, if found, terminate the string there.
					char* pQuote = pServiceName;
					pQuote = strrchr(pServiceName, '\"');
					if (pQuote)
						*pQuote = 0;
				}

				if (*pServiceName && (_strcmpi(pServiceName, UltraVNCService::service_name) != 0))
				{
					strncpy_s(UltraVNCService::service_name, 256, pServiceName, 256);
					UltraVNCService::service_name[255] = 0;
				}
				serviceHelpers::Real_stop_service();
				UltraVNCService::uninstall_service();
				return return2(0);
			}
			if (strncmp(&szCmdLine[i], winvncPreConnect, strlen(winvncPreConnect)) == 0)
			{
				i += strlen(winvncPreConnect);
				PreConnect = true;
				continue;
			}
			if (strncmp(&szCmdLine[i], winvncConfig, strlen(winvncConfig)) == 0) {
				i += strlen(winvncConfig);
				i += configfileskip; // was already extracted, just skip chars	
				continue;
			}
			if (strncmp(&szCmdLine[i], winvncRunService, strlen(winvncRunService)) == 0)
			{
				//Run as service
				if (!Myinit(hInstance)) return return2(0);
				settings->setRunningFromExternalService(true);
				int return2value = WinVNCAppMain();
				return return2(return2value);
			}

			if (strncmp(&szCmdLine[i], winvncRunServiceRdp, strlen(winvncRunServiceRdp)) == 0)
			{
				//Run as service
				if (!Myinit(hInstance)) return return2(0);
				settings->setRunningFromExternalService(true);
				settings->setRunningFromExternalServiceRdp(true);
				int return2value = WinVNCAppMain();
				return return2(return2value);
			}
			if (strncmp(&szCmdLine[i], winvncStartService, strlen(winvncStartService)) == 0)
			{
				UltraVNCService::start_service(szCmdLine);
				return return2(0);
			}
			if (strncmp(&szCmdLine[i], winvncmulti, strlen(winvncmulti)) == 0)
			{
				allowMultipleInstances = true;
				i += strlen(winvncmulti);
				continue;
			}
			
			// Either the user gave the -help option or there is something odd on the cmd-line!

			// Show the usage dialog
			MessageBoxSecure(NULL, winvncUsageText, sz_ID_WINVNC_USAGE, MB_OK | MB_ICONINFORMATION);
			break;
		};

		if (!argfound)
			MessageBoxSecure(NULL, winvncUsageText, sz_ID_WINVNC_USAGE, MB_OK | MB_ICONINFORMATION);
	}
	catch (...) {
		return return2(0);
	}

	return return2(0);
}

// rdv&sf@2007 - New TrayIcon impuDEsktop/impersonation thread stuff

DWORD WINAPI imp_desktop_thread(LPVOID lpParam)
{
	vncServer *server = (vncServer *)lpParam;
	HDESK desktop;
	//vnclog.Print(LL_INTERR, VNCLOG("SelectDesktop \n"));
	//vnclog.Print(LL_INTERR, VNCLOG("OpenInputdesktop2 NULL\n"));
	desktop = OpenInputDesktop(0, FALSE,
								DESKTOP_CREATEMENU | DESKTOP_CREATEWINDOW |
								DESKTOP_ENUMERATE | DESKTOP_HOOKCONTROL |
								DESKTOP_WRITEOBJECTS | DESKTOP_READOBJECTS |
								DESKTOP_SWITCHDESKTOP | GENERIC_WRITE
								);

	if (desktop == NULL)
		vnclog.Print(LL_INTERR, VNCLOG("OpenInputdesktop Error \n"));

	HDESK old_desktop = GetThreadDesktop(GetCurrentThreadId());
	DWORD dummy;

	char new_name[256];

	if (!GetUserObjectInformation(desktop, UOI_NAME, &new_name, 256, &dummy))
	{
		vnclog.Print(LL_INTERR, VNCLOG("!GetUserObjectInformation \n"));
	}

	vnclog.Print(LL_INTERR, VNCLOG("SelectHDESK to %s (%x) from %x\n"), new_name, desktop, old_desktop);

	if (!SetThreadDesktop(desktop))
	{
		vnclog.Print(LL_INTERR, VNCLOG("SelectHDESK:!SetThreadDesktop \n"));
	}

//	ImpersonateCurrentUser_();

	char m_username[UNLEN+1];
	HWINSTA station = GetProcessWindowStation();
	if (station != NULL)
	{
		DWORD usersize;
		GetUserObjectInformation(station, UOI_USER_SID, NULL, 0, &usersize);
		SetLastError(0);
		if (usersize != 0)
		{
			DWORD length = sizeof(m_username);
			if (GetUserName(m_username, &length) == 0)
			{
				UINT error = GetLastError();
				if (error != ERROR_NOT_LOGGED_ON)
				{
					vnclog.Print(LL_INTERR, VNCLOG("GetUsername error %d\n"), GetLastError());
					SetThreadDesktop(old_desktop);
                	CloseDesktop(desktop);
					Sleep(500);
					return FALSE;
				}
			}
		}
	}
    vnclog.Print(LL_INTERR, VNCLOG("Username %s \n"),m_username);

	// Create Tray icon and menu
	auto menu = std::make_unique<vncMenu>(server);
	if(menu == NULL){
		vnclog.Print(LL_INTERR, VNCLOG("failed to create tray menu\n"));
		PostQuitMessage(0);
	}

	// Drain queued input before blocking. PeekMessage can mark further input
	// as already seen, and MsgWaitForMultipleObjects wakes only for new input.
	MSG msg;
	while (!fShutdownOrdered)
	{
		if (hShutdownEvent && WaitForSingleObject(hShutdownEvent, 0) == WAIT_OBJECT_0) {
			fShutdownOrdered = true;
			break;
		}
		if (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE)) {
			if (msg.message == WM_QUIT)
				break;
			TranslateMessage(&msg);
			DispatchMessage(&msg);
			continue;
		}
		DWORD result = MsgWaitForMultipleObjects(hShutdownEvent ? 1 : 0, &hShutdownEvent,
			FALSE, INFINITE, QS_ALLINPUT);
		if (result == WAIT_FAILED || (hShutdownEvent && result == WAIT_OBJECT_0))
			fShutdownOrdered = true;
	}
	if (fShutdownOrdered && menu)
		menu->Shutdown(true);

	//vnclog.Print(LL_INTERR, VNCLOG("GetMessage stop \n"));
	SetThreadDesktop(old_desktop);
	CloseDesktop(desktop);
//	RevertToSelf();
	return 0;
}

// This is the main routine for UltraVNC Server when running as an application
// (under Windows 95 or Windows NT)
// Under NT, UltraVNC Server can also run as a service. The WinVNCServerMain routine,
// defined in the vncService header, is used instead when running as a service.

int WinVNCAppMain()
{
	vnclog.SetPath(settings->getDebugPath());
	vnclog.SetLevel(settings->getDebugLevel());
	vnclog.SetMode(settings->getDebugMode());
	vnclog.SetFile();

	vnclog.Print(-1, VNCLOG("WinVNCAPPMain-----Application started\n"));

	// Set this process to be the last application to be shut down.
	// Check for previous instances of UltraVNC Server!
	auto  instancehan = std::make_unique<vncInstHandler>();
	if (!allowMultipleInstances) // this allow to overwrite the multiple instance check
	{
		if (!instancehan->Init())
		{
    		vnclog.Print(LL_INTINFO, VNCLOG("%s -- exiting\n"), sz_ID_ANOTHER_INST);
			// We don't allow multiple instances!
			if (!settings->RunningFromExternalService())
				MessageBoxSecure(NULL, sz_ID_ANOTHER_INST, szAppName, MB_OK);
			return 0;
		}
	}

	//vnclog.Print(LL_INTINFO, VNCLOG("***** DBG - Previous instance checked - Trying to create server\n"));
	// CREATE SERVER
	vncServer server;

	// Set the name and port number
	server.SetName(szAppName);
	vnclog.Print(LL_STATE, VNCLOG("server created ok\n"));
	///uninstall driver before cont

	// sf@2007 - New impersonation thread stuff for Tray icon & menu
	// Subscribe to shutdown event
	hShutdownEvent = OpenEvent(EVENT_ALL_ACCESS, FALSE, NXVNC_EVENT_SESSION);
	//vnclog.Print(LL_STATE, VNCLOG("***************** SDEvent created \n"));
	// Create the timer that looks periodicaly for shutdown event
	mmRes = -1;
	//InitSDTimer();

	while ( !fShutdownOrdered)
	{
		//vnclog.Print(LL_STATE, VNCLOG("################## Creating Imp Thread : %d \n"), nn);

		HANDLE threadHandle;
		DWORD dwTId;
		threadHandle = CreateThread(NULL, 0, imp_desktop_thread, &server, 0, &dwTId);

		if (threadHandle)
		{
			WaitForSingleObject( threadHandle, INFINITE );
			CloseHandle(threadHandle);
		}
		vnclog.Print(LL_STATE, VNCLOG("################## Closing Imp Thread\n"));
	}
	fShutdownOrdered = true;

	if (hShutdownEvent)CloseHandle(hShutdownEvent);
	vnclog.Print(LL_STATE, VNCLOG("################## SHUTING DOWN SERVER ####################\n"));

	VNC_OSVersion::releaseInstance();
	return 1;
};
