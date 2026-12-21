// This file is part of UltraVNC
// https://github.com/ultravnc/UltraVNC
// https://uvnc.com/
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// SPDX-FileCopyrightText: Copyright (C) 2002-2025 UltraVNC Team Members. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999-2002 Vdacc-VNC & eSVNC Projects. All Rights Reserved.
//


#include "stdhdrs.h"
#include "common/branding.h"
#include <windows.h>
#include <wtsapi32.h>
#include "common/win32_helpers.h"
#include "common/inifile.h"
#include "UltraVNCService.h"
#include <userenv.h>
#include <shlobj.h>
#include <sddl.h>
#include <direct.h>
#include <errno.h>
#include <fstream>
#include "Localization.h"
#include "SettingsManager.h"
#include "ConfigPaths.h"
#include <atomic>
#include <mutex>



SERVICE_STATUS UltraVNCService::serviceStatus{};
SERVICE_STATUS_HANDLE UltraVNCService::serviceStatusHandle = NULL;
char UltraVNCService::service_path[MAX_PATH]{};
char UltraVNCService::service_name[256] = NXVNC_SERVICE_NAME;
char UltraVNCService::app_path[APP_PATH_SIZE]{};
int UltraVNCService::kickrdp = 0;
PROCESS_INFORMATION  UltraVNCService::ProcessInfo{};
// The dispatcher and the service thread share status and the wake handle.
// Only the service thread owns the worker and the per-session handles.
static std::mutex statusLock;
static HANDLE serviceWake = NULL;
static std::atomic<bool> stopRequested{false};
static std::atomic<bool> applyPending{false};
static std::atomic<bool> clearConsole{false};
static std::atomic<bool> disconnectPending{false};

static bool restartOrStop()
{
	return stopRequested || applyPending;
}

char* UltraVNCService::app_name = NXVNC_PRODUCT_NAME;
char  UltraVNCService::cmdtext[256]{};
char UltraVNCService::configfilename[MAX_PATH] = "";
char UltraVNCService::inifile[MAX_PATH] = "";
IniFile UltraVNCService::iniFileService;

static DWORD SelectServiceIni(char* inifile, size_t size, const char* configfilename)
{
	ConfigLocation shared = GetConfigLocation(CSIDL_COMMON_APPDATA);
	if (shared.folder[0] == '\0')
		return ERROR_PATH_NOT_FOUND;
	if (_snprintf_s(inifile, size, _TRUNCATE, "%s\\%s", shared.folder, configfilename) < 0)
		return ERROR_FILENAME_EXCED_RANGE;
	if (!IsReadableFile(inifile) && !CreateSharedConfigFolder())
		return GetLastError();
	return NO_ERROR;
}

UltraVNCService::UltraVNCService()
{
	
}

////////////////////////////////////////////////////////////////////////////////
void WINAPI UltraVNCService::service_main(DWORD argc, LPTSTR* argv) {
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
    /* initialise service status */
    serviceStatus.dwServiceType=SERVICE_WIN32_OWN_PROCESS;
    serviceStatus.dwCurrentState=SERVICE_STOPPED;
    serviceStatus.dwControlsAccepted=0;
    serviceStatus.dwWin32ExitCode=NO_ERROR;
    serviceStatus.dwServiceSpecificExitCode=NO_ERROR;
    serviceStatus.dwCheckPoint=0;
    serviceStatus.dwWaitHint=0;
	if (strcmp(argv[0], service_name) == 0) {
		strcpy_s(configfilename, INIFILE_NAME);
	}
	else
	{
		strcpy_s(configfilename, argv[0]);
		strcat_s(configfilename, ".ini");
	}

	DWORD configError = SelectServiceIni(inifile, sizeof(inifile), configfilename);
	if (configError == NO_ERROR) {
		iniFileService.setIniFile(inifile);
		settings->Initialize(inifile);
	}

    typedef SERVICE_STATUS_HANDLE (WINAPI * pfnRegisterServiceCtrlHandlerEx)(LPCTSTR, LPHANDLER_FUNCTION_EX, LPVOID);
    helper::DynamicFn<pfnRegisterServiceCtrlHandlerEx> pRegisterServiceCtrlHandlerEx("advapi32.dll","RegisterServiceCtrlHandlerExA");

    if (pRegisterServiceCtrlHandlerEx.isValid())
      serviceStatusHandle = (*pRegisterServiceCtrlHandlerEx)(service_name, control_handler_ex, 0);
    else 
      serviceStatusHandle = RegisterServiceCtrlHandler(service_name, control_handler);

	if (!serviceStatusHandle)
		return;

	{
		std::lock_guard<std::mutex> lock(statusLock);
		serviceStatus.dwCurrentState = SERVICE_START_PENDING;
		SetServiceStatus(serviceStatusHandle, &serviceStatus);
		stopRequested = false;
		applyPending = false;
		disconnectPending = false;
		serviceWake = CreateEvent(NULL, FALSE, FALSE, NULL);
		if (!serviceWake || configError != NO_ERROR) {
			serviceStatus.dwWin32ExitCode = configError ? configError : GetLastError();
			if (serviceWake)
				CloseHandle(serviceWake);
			serviceWake = NULL;
			serviceStatus.dwCurrentState = SERVICE_STOPPED;
			SetServiceStatus(serviceStatusHandle, &serviceStatus);
			return;
		}
		serviceStatus.dwControlsAccepted = SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN |
			SERVICE_ACCEPT_SESSIONCHANGE | SERVICE_ACCEPT_PRESHUTDOWN;
		serviceStatus.dwCurrentState = SERVICE_RUNNING;
		SetServiceStatus(serviceStatusHandle, &serviceStatus);
	}

	Restore_after_reboot();
	bool coldStart = true;
	DWORD error = NO_ERROR;
	while (!stopRequested) {
		error = monitorSessions(coldStart);
		if (error != NO_ERROR)
			break;
		coldStart = false;
	}

	std::lock_guard<std::mutex> lock(statusLock);
	CloseHandle(serviceWake);
	serviceWake = NULL;
	serviceStatus.dwControlsAccepted = 0;
	serviceStatus.dwWaitHint = 0;
	serviceStatus.dwWin32ExitCode = error;
	serviceStatus.dwCurrentState = SERVICE_STOPPED;
	SetServiceStatus(serviceStatusHandle, &serviceStatus);
}
////////////////////////////////////////////////////////////////////////////////
void WINAPI UltraVNCService::control_handler(DWORD controlCode)
{
  control_handler_ex(controlCode, 0, 0, 0);
}
DWORD WINAPI UltraVNCService::control_handler_ex(DWORD controlCode, DWORD dwEventType, LPVOID lpEventData, LPVOID lpContext) {
	std::lock_guard<std::mutex> lock(statusLock);
	if (controlCode == SERVICE_CONTROL_INTERROGATE)
		return NO_ERROR;
	if (serviceStatus.dwCurrentState != SERVICE_RUNNING)
		return ERROR_SERVICE_CANNOT_ACCEPT_CTRL;

	switch (controlCode) {
	case SERVICE_CONTROL_PRESHUTDOWN:
	case SERVICE_CONTROL_SHUTDOWN:
	case SERVICE_CONTROL_STOP:
		stopRequested = true;
		serviceStatus.dwCurrentState = SERVICE_STOP_PENDING;
		serviceStatus.dwControlsAccepted = 0;
		serviceStatus.dwWaitHint = 30000;
		SetServiceStatus(serviceStatusHandle, &serviceStatus);
		break;
	case NXVNC_CONTROL_APPLY:
		applyPending = true;
		break;
	case SERVICE_CONTROL_SESSIONCHANGE:
		if (dwEventType != WTS_REMOTE_DISCONNECT || !clearConsole)
			return NO_ERROR;
		// Keep the console reconnect delay off the SCM dispatcher thread.
		disconnectPending = true;
		break;
	default:
		return ERROR_CALL_NOT_IMPLEMENTED;
	}
	SetEvent(serviceWake);
	return NO_ERROR;
}
////////////////////////////////////////////////////////////////////////////////
int UltraVNCService::start_service(char *cmd) {
	strcpy_s(cmdtext,256,cmd);
    SERVICE_TABLE_ENTRY serviceTable[]={
	 {service_name, service_main},
        {0, 0}
    };

    if(!StartServiceCtrlDispatcher(serviceTable)) {
        return 1;
    }
    return 0; /* NT service started */
}
////////////////////////////////////////////////////////////////////////////////
void UltraVNCService::set_service_description()
{
    // Add service description 
	DWORD	dw;
	HKEY hKey;
	char tempName[256];
    char desc[] = NXVNC_SERVICE_DESCRIPTION;
	_snprintf_s(tempName,  sizeof tempName, "SYSTEM\\CurrentControlSet\\Services\\%s", service_name);
	RegCreateKeyEx(HKEY_LOCAL_MACHINE,
						tempName,
						0,
						REG_NONE,
						REG_OPTION_NON_VOLATILE,
						KEY_READ|KEY_WRITE,
						NULL,
						&hKey,
						&dw);
	RegSetValueEx(hKey,
					"Description",
					0,
					REG_SZ,
					(const BYTE *)desc,
					strlen(desc)+1);


	RegCloseKey(hKey);
}


// List of other required services ("dependency 1\0dependency 2\0\0")
// *** These need filling in properly
#define VNCDEPENDENCIES    "Tcpip\0\0"



int UltraVNCService::install_service(void) {
    SC_HANDLE scm, service;
	pad();

    scm=OpenSCManager(0, 0, SC_MANAGER_CREATE_SERVICE);
    if(!scm) {
        MessageBoxSecure(NULL, sz_ID_FAILED_OPEN_SVC_MGR,
            app_name, MB_ICONERROR);
        return 1;
    }
    // A custom -install name keeps its own display name: display names must be unique.
    const char* display_name = strcmp(service_name, NXVNC_SERVICE_NAME) == 0 ? NXVNC_PRODUCT_NAME : service_name;
    service=CreateService(scm,service_name, display_name, SERVICE_ALL_ACCESS,
                          SERVICE_WIN32_OWN_PROCESS,
                          SERVICE_AUTO_START, SERVICE_ERROR_NORMAL, service_path,
        NULL, NULL, VNCDEPENDENCIES, NULL, NULL);
	if (service) {
		set_service_description();
	} else if (GetLastError() == ERROR_SERVICE_EXISTS) {
		// Setup preserves the registration on upgrade.
		service = OpenService(scm, service_name, SERVICE_CHANGE_CONFIG | SERVICE_START);
	}
	if (!service) {
		MessageBoxSecure(NULL, GetLastError() == ERROR_ACCESS_DENIED ?
			sz_ID_FAILED_PERMISSION_DENIED : sz_ID_FAILED_CREATE_SVC, app_name, MB_ICONERROR);
		CloseServiceHandle(scm);
		return 1;
	}

	SC_ACTION actions[] = {
		{ SC_ACTION_RESTART, 5000 },
		{ SC_ACTION_RESTART, 5000 },
		{ SC_ACTION_RESTART, 30000 }
	};
	SERVICE_FAILURE_ACTIONS recovery{};
	recovery.dwResetPeriod = 24 * 60 * 60;
	recovery.cActions = ARRAYSIZE(actions);
	recovery.lpsaActions = actions;
	BOOL configured = ChangeServiceConfig2(service, SERVICE_CONFIG_FAILURE_ACTIONS, &recovery);
	if (!configured) {
		char message[160];
		sprintf_s(message, "Failed to configure service recovery (Windows error %lu).", GetLastError());
		MessageBoxSecure(NULL, message, app_name, MB_ICONERROR);
	}
	CloseServiceHandle(service);
	CloseServiceHandle(scm);
	return configured ? 0 : 1;
}
////////////////////////////////////////////////////////////////////////////////
int UltraVNCService::uninstall_service(void) {
    SC_HANDLE scm, service;
    SERVICE_STATUS serviceStatus;

    scm=OpenSCManager(0, 0, SC_MANAGER_CONNECT);
    if(!scm) {
        MessageBoxSecure(NULL, sz_ID_FAILED_OPEN_SVC_MGR,
            app_name, MB_ICONERROR);
        return 1;
    }

	service=OpenService(scm, service_name,
        SERVICE_QUERY_STATUS | DELETE);
    if(!service) {
		DWORD myerror=GetLastError();
		if (myerror==ERROR_ACCESS_DENIED)
		{
			MessageBoxSecure(NULL, sz_ID_FAILED_PERMISSION_DENIED,
            app_name, MB_ICONERROR);
			CloseServiceHandle(scm);
			return 1;
		}
		if (myerror==ERROR_SERVICE_DOES_NOT_EXIST)
		{
			CloseServiceHandle(scm);
			return 1;
		}

        MessageBoxSecure(NULL, sz_ID_FAILED_OPEN_SVC,
            app_name, MB_ICONERROR);
        CloseServiceHandle(scm);
        return 1;
    }
    if(!QueryServiceStatus(service, &serviceStatus)) {
        MessageBoxSecure(NULL, sz_ID_FAILED_QUERY_SVC_STATUS,
            app_name, MB_ICONERROR);
        CloseServiceHandle(service);
        CloseServiceHandle(scm);
        return 1;
    }
    if(serviceStatus.dwCurrentState!=SERVICE_STOPPED) {
        CloseServiceHandle(service);
        CloseServiceHandle(scm);
		Sleep(2500);uninstall_service();
        return 1;
    }
    if(!DeleteService(service)) {
        MessageBoxSecure(NULL, sz_ID_FAILED_DELETE_SVC,
            app_name, MB_ICONERROR);
        CloseServiceHandle(service);
        CloseServiceHandle(scm);
        return 1;
    }
    CloseServiceHandle(service);
    CloseServiceHandle(scm);
    return 0;
}
////////////////////////////////////////////////////////////////////////////////
int UltraVNCService::pad()
{
	char dir[MAX_PATH], *ptr;
	char exe_file_name[MAX_PATH];
	GetModuleFileName(0, exe_file_name, MAX_PATH);
    /* set current directory */
    strcpy_s(dir, exe_file_name);
    ptr=strrchr(dir, '\\'); /* last backslash */
    if(ptr)
        ptr[1]='\0'; /* truncate program name */
    if(!SetCurrentDirectory(dir)) {
        return 1;
    }

    strcpy_s(service_path, "\"");
    strcat_s(service_path, exe_file_name);
	strcat_s(service_path, "\"");
	strcat_s(service_path, " -service");
	return 0;
}
////////////////////////////////////////////////////////////////////////////////
////////////////////////////////////////////////////////////////////////////////
BOOL UltraVNCService::CreateServiceSafeBootKey()
{
	HKEY hKey;
	DWORD dwDisp = 0;
	LONG lSuccess;
	char szKey[1024];
	_snprintf_s(szKey, 1024, "SYSTEM\\CurrentControlSet\\Control\\SafeBoot\\%s\\%s", "Network", service_name);
	lSuccess = RegCreateKeyEx(HKEY_LOCAL_MACHINE, szKey, 0L, NULL, REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS, NULL, &hKey, &dwDisp);
	if (lSuccess == ERROR_SUCCESS)
	{
    RegSetValueEx(hKey, NULL, 0, REG_SZ, (unsigned char*)"Service", 8);
		RegCloseKey(hKey);
		return TRUE;
	}
	else
		return FALSE;
}
////////////////////////////////////////////////////////////////////////////////
void UltraVNCService::Set_Safemode()
{
	OSVERSIONINFO OSversion;	
	OSversion.dwOSVersionInfoSize=sizeof(OSVERSIONINFO);
	GetVersionEx(&OSversion);
	if(OSversion.dwMajorVersion<6)
			{
					char drivepath[150];
					char systemdrive[150];
					char stringvalue[512];
					GetEnvironmentVariable("SYSTEMDRIVE", systemdrive, 150);
					strcat_s(systemdrive,"/boot.ini");
					GetPrivateProfileString("boot loader","default","",drivepath,150,systemdrive);
					if (strlen(drivepath)==0) return;
					GetPrivateProfileString("operating systems",drivepath,"",stringvalue,512,systemdrive);
					if (strlen(stringvalue)==0) return;
					strcat_s(stringvalue," /safeboot:network");
					SetFileAttributes(systemdrive,FILE_ATTRIBUTE_NORMAL);
					WritePrivateProfileString("operating systems",drivepath,stringvalue,systemdrive);


			}
			else
			{

#ifdef _X64
			char systemroot[150];
			GetEnvironmentVariable("SystemRoot", systemroot, 150);
			char exe_file_name[MAX_PATH];
			char parameters[MAX_PATH];
			strcpy_s(exe_file_name,systemroot);
			strcat_s(exe_file_name,"\\system32\\");
			strcat_s(exe_file_name,"bcdedit.exe");
			strcpy_s(parameters,"/set safeboot network");
			SHELLEXECUTEINFO shExecInfo;
			shExecInfo.cbSize = sizeof(SHELLEXECUTEINFO);
			shExecInfo.fMask = NULL;
			shExecInfo.hwnd = GetForegroundWindow();
			shExecInfo.lpVerb = "runas";
			shExecInfo.lpFile = exe_file_name;
			shExecInfo.lpParameters = parameters;
			shExecInfo.lpDirectory = NULL;
			shExecInfo.nShow = SW_HIDE;
			shExecInfo.hInstApp = NULL;
			ShellExecuteEx(&shExecInfo);
#else

			typedef BOOL (WINAPI *LPFN_Wow64DisableWow64FsRedirection)(PVOID* OldValue);
			typedef BOOL (WINAPI *LPFN_Wow64RevertWow64FsRedirection)(PVOID OldValue);
			PVOID OldValue;  
			LPFN_Wow64DisableWow64FsRedirection pfnWow64DisableWowFsRedirection = (LPFN_Wow64DisableWow64FsRedirection)GetProcAddress(GetModuleHandle("kernel32"),"Wow64DisableWow64FsRedirection");
			LPFN_Wow64RevertWow64FsRedirection pfnWow64RevertWow64FsRedirection = (LPFN_Wow64RevertWow64FsRedirection)GetProcAddress(GetModuleHandle("kernel32"),"Wow64RevertWow64FsRedirection");
			if (pfnWow64DisableWowFsRedirection && pfnWow64RevertWow64FsRedirection) 
			{
				if(TRUE == pfnWow64DisableWowFsRedirection(&OldValue))
					{
						char systemroot[150];
						GetEnvironmentVariable("SystemRoot", systemroot, 150);
						char exe_file_name[MAX_PATH];
						char parameters[MAX_PATH];
						strcpy_s(exe_file_name,systemroot);
						strcat_s(exe_file_name,"\\system32\\");
						strcat_s(exe_file_name,"bcdedit.exe");
						strcpy_s(parameters,"/set safeboot network");
						SHELLEXECUTEINFO shExecInfo;
						shExecInfo.cbSize = sizeof(SHELLEXECUTEINFO);
						shExecInfo.fMask = NULL;
						shExecInfo.hwnd = GetForegroundWindow();
						shExecInfo.lpVerb = "runas";
						shExecInfo.lpFile = exe_file_name;
						shExecInfo.lpParameters = parameters;
						shExecInfo.lpDirectory = NULL;
						shExecInfo.nShow = SW_HIDE;
						shExecInfo.hInstApp = NULL;
						ShellExecuteEx(&shExecInfo);
						pfnWow64RevertWow64FsRedirection(OldValue);
					}
				else
				{
					char systemroot[150];
					GetEnvironmentVariable("SystemRoot", systemroot, 150);
					char exe_file_name[MAX_PATH];
					char parameters[MAX_PATH];
					strcpy_s(exe_file_name,systemroot);
					strcat_s(exe_file_name,"\\system32\\");
					strcat_s(exe_file_name,"bcdedit.exe");
					strcpy_s(parameters,"/set safeboot network");
					SHELLEXECUTEINFO shExecInfo;
					shExecInfo.cbSize = sizeof(SHELLEXECUTEINFO);
					shExecInfo.fMask = NULL;
					shExecInfo.hwnd = GetForegroundWindow();
					shExecInfo.lpVerb = "runas";
					shExecInfo.lpFile = exe_file_name;
					shExecInfo.lpParameters = parameters;
					shExecInfo.lpDirectory = NULL;
					shExecInfo.nShow = SW_HIDE;
					shExecInfo.hInstApp = NULL;
					ShellExecuteEx(&shExecInfo);
				}
			}
			else
			{
				char systemroot[150];
				GetEnvironmentVariable("SystemRoot", systemroot, 150);
				char exe_file_name[MAX_PATH];
				char parameters[MAX_PATH];
				strcpy_s(exe_file_name,systemroot);
				strcat_s(exe_file_name,"\\system32\\");
				strcat_s(exe_file_name,"bcdedit.exe");
				strcpy_s(parameters,"/set safeboot network");
				SHELLEXECUTEINFO shExecInfo;
				shExecInfo.cbSize = sizeof(SHELLEXECUTEINFO);
				shExecInfo.fMask = NULL;
				shExecInfo.hwnd = GetForegroundWindow();
				shExecInfo.lpVerb = "runas";
				shExecInfo.lpFile = exe_file_name;
				shExecInfo.lpParameters = parameters;
				shExecInfo.lpDirectory = NULL;
				shExecInfo.nShow = SW_HIDE;
				shExecInfo.hInstApp = NULL;
				ShellExecuteEx(&shExecInfo);
			}
#endif

			}
}

BOOL UltraVNCService::reboot()
{
	HANDLE hToken; 
    TOKEN_PRIVILEGES tkp; 
    if (OpenProcessToken(    GetCurrentProcess(),
                TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, 
                & hToken)) 
		{
			LookupPrivilegeValue(    NULL,  SE_SHUTDOWN_NAME,  & tkp.Privileges[0].Luid);          
			tkp.PrivilegeCount = 1; 
			tkp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED; 
			if(AdjustTokenPrivileges(    hToken,  FALSE,  & tkp,  0,  (PTOKEN_PRIVILEGES)NULL,  0))
				{
					ExitWindowsEx(EWX_REBOOT, 0);
				}
		}
	return TRUE;
}

BOOL UltraVNCService::Force_reboot()
{
	HANDLE hToken; 
    TOKEN_PRIVILEGES tkp; 
    if (OpenProcessToken(    GetCurrentProcess(),
                TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, 
                & hToken)) 
		{
			LookupPrivilegeValue(    NULL,  SE_SHUTDOWN_NAME,  & tkp.Privileges[0].Luid);          
			tkp.PrivilegeCount = 1; 
			tkp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED; 
			if(AdjustTokenPrivileges(    hToken,  FALSE,  & tkp,  0,  (PTOKEN_PRIVILEGES)NULL,  0))
				{
					OSVERSIONINFO OSversion;	
					OSversion.dwOSVersionInfoSize=sizeof(OSVERSIONINFO);
					GetVersionEx(&OSversion);
					if(OSversion.dwMajorVersion<6)
					{
					ExitWindowsEx(EWX_REBOOT|EWX_FORCEIFHUNG, 0);
					}
					else
					{
					ExitWindowsEx(EWX_REBOOT|EWX_FORCE, 0);
					}
				}
		}
	return TRUE;
}

void UltraVNCService::Reboot_with_force_reboot()
{
	Force_reboot();

}

void UltraVNCService::Reboot_with_force_reboot_elevated()
{
	char exe_file_name[MAX_PATH];
	GetModuleFileName(0, exe_file_name, MAX_PATH);
	SHELLEXECUTEINFO shExecInfo;
	shExecInfo.cbSize = sizeof(SHELLEXECUTEINFO);
	shExecInfo.fMask = NULL;
	shExecInfo.hwnd = GetForegroundWindow();
	shExecInfo.lpVerb = "runas";
	shExecInfo.lpFile = exe_file_name;
	shExecInfo.lpParameters = "-rebootforce";
	shExecInfo.lpDirectory = NULL;
	shExecInfo.nShow = SW_HIDE;
	shExecInfo.hInstApp = NULL;
	ShellExecuteEx(&shExecInfo);
}

void UltraVNCService::Reboot_in_safemode()
{
	if (CreateServiceSafeBootKey()) 
		{
			Set_Safemode();
			reboot();
		}

}

void UltraVNCService::Reboot_in_safemode_elevated()
{
	char exe_file_name[MAX_PATH];
	GetModuleFileName(0, exe_file_name, MAX_PATH);
	SHELLEXECUTEINFO shExecInfo;
	shExecInfo.cbSize = sizeof(SHELLEXECUTEINFO);
	shExecInfo.fMask = NULL;
	shExecInfo.hwnd = GetForegroundWindow();
	shExecInfo.lpVerb = "runas";
	shExecInfo.lpFile = exe_file_name;
	shExecInfo.lpParameters = "-rebootsafemode";
	shExecInfo.lpDirectory = NULL;
	shExecInfo.nShow = SW_HIDE;
	shExecInfo.hInstApp = NULL;
	ShellExecuteEx(&shExecInfo);
}

////////////////// ALL /////////////////////////////
////////////////////////////////////////////////////

BOOL UltraVNCService::DeleteServiceSafeBootKey()
{
	LONG lSuccess;
	char szKey[1024];
	_snprintf_s(szKey, 1024, "SYSTEM\\CurrentControlSet\\Control\\SafeBoot\\%s\\%s", "Network", service_name);
	lSuccess = RegDeleteKey(HKEY_LOCAL_MACHINE, szKey);
	return lSuccess == ERROR_SUCCESS;

}

void UltraVNCService::Restore_safemode()
{
	OSVERSIONINFO OSversion;	
	OSversion.dwOSVersionInfoSize=sizeof(OSVERSIONINFO);
	GetVersionEx(&OSversion);
	if(OSversion.dwMajorVersion<6)
		{
			char drivepath[150];
			char systemdrive[150];
			char stringvalue[512];
			GetEnvironmentVariable("SYSTEMDRIVE", systemdrive, 150);
			strcat_s(systemdrive,"/boot.ini");
			GetPrivateProfileString("boot loader","default","",drivepath,150,systemdrive);
			if (strlen(drivepath)==0) return;
			GetPrivateProfileString("operating systems",drivepath,"",stringvalue,512,systemdrive);
			if (strlen(stringvalue)==0) return;
			char* p = strrchr(stringvalue, '/');
			if (p == NULL) return;
				*p = '\0';
			WritePrivateProfileString("operating systems",drivepath,stringvalue,systemdrive);		
			SetFileAttributes(systemdrive,FILE_ATTRIBUTE_READONLY);
		}
	else
		{
#ifdef _X64
			char systemroot[150];
			GetEnvironmentVariable("SystemRoot", systemroot, 150);
			char exe_file_name[MAX_PATH];
			char parameters[MAX_PATH];
			strcpy_s(exe_file_name,systemroot);
			strcat_s(exe_file_name,"\\system32\\");
			strcat_s(exe_file_name,"bcdedit.exe");
			strcpy_s(parameters,"/deletevalue safeboot");
			SHELLEXECUTEINFO shExecInfo;
			shExecInfo.cbSize = sizeof(SHELLEXECUTEINFO);
			shExecInfo.fMask = NULL;
			shExecInfo.hwnd = GetForegroundWindow();
			shExecInfo.lpVerb = "runas";
			shExecInfo.lpFile = exe_file_name;
			shExecInfo.lpParameters = parameters;
			shExecInfo.lpDirectory = NULL;
			shExecInfo.nShow = SW_HIDE;
			shExecInfo.hInstApp = NULL;
			ShellExecuteEx(&shExecInfo);
#else
			typedef BOOL (WINAPI *LPFN_Wow64DisableWow64FsRedirection)(PVOID* OldValue);
			typedef BOOL (WINAPI *LPFN_Wow64RevertWow64FsRedirection)(PVOID OldValue);
			PVOID OldValue;  
			LPFN_Wow64DisableWow64FsRedirection pfnWow64DisableWowFsRedirection = (LPFN_Wow64DisableWow64FsRedirection)GetProcAddress(GetModuleHandle("kernel32"),"Wow64DisableWow64FsRedirection");
			LPFN_Wow64RevertWow64FsRedirection pfnWow64RevertWow64FsRedirection = (LPFN_Wow64RevertWow64FsRedirection)GetProcAddress(GetModuleHandle("kernel32"),"Wow64RevertWow64FsRedirection");
			if (pfnWow64DisableWowFsRedirection && pfnWow64RevertWow64FsRedirection)  ///win32 on x64 system
			{
				if(TRUE == pfnWow64DisableWowFsRedirection(&OldValue))
					{
						char systemroot[150];
						GetEnvironmentVariable("SystemRoot", systemroot, 150);
						char exe_file_name[MAX_PATH];
						char parameters[MAX_PATH];
						strcpy_s(exe_file_name,systemroot);
						strcat_s(exe_file_name,"\\system32\\");
						strcat_s(exe_file_name,"bcdedit.exe");
						strcpy_s(parameters,"/deletevalue safeboot");
						SHELLEXECUTEINFO shExecInfo;
						shExecInfo.cbSize = sizeof(SHELLEXECUTEINFO);
						shExecInfo.fMask = NULL;
						shExecInfo.hwnd = GetForegroundWindow();
						shExecInfo.lpVerb = "runas";
						shExecInfo.lpFile = exe_file_name;
						shExecInfo.lpParameters = parameters;
						shExecInfo.lpDirectory = NULL;
						shExecInfo.nShow = SW_HIDE;
						shExecInfo.hInstApp = NULL;
						ShellExecuteEx(&shExecInfo);
						pfnWow64RevertWow64FsRedirection(OldValue);
					}
				else
				{
					char systemroot[150];
					GetEnvironmentVariable("SystemRoot", systemroot, 150);
					char exe_file_name[MAX_PATH];
					char parameters[MAX_PATH];
					strcpy_s(exe_file_name,systemroot);
					strcat_s(exe_file_name,"\\system32\\");
					strcat_s(exe_file_name,"bcdedit.exe");
					strcpy_s(parameters,"/deletevalue safeboot");
					SHELLEXECUTEINFO shExecInfo;
					shExecInfo.cbSize = sizeof(SHELLEXECUTEINFO);
					shExecInfo.fMask = NULL;
					shExecInfo.hwnd = GetForegroundWindow();
					shExecInfo.lpVerb = "runas";
					shExecInfo.lpFile = exe_file_name;
					shExecInfo.lpParameters = parameters;
					shExecInfo.lpDirectory = NULL;
					shExecInfo.nShow = SW_HIDE;
					shExecInfo.hInstApp = NULL;
					ShellExecuteEx(&shExecInfo);
				}
			}
			else  //win32 on W32
			{
				char systemroot[150];
				GetEnvironmentVariable("SystemRoot", systemroot, 150);
				char exe_file_name[MAX_PATH];
				char parameters[MAX_PATH];
				strcpy_s(exe_file_name,systemroot);
				strcat_s(exe_file_name,"\\system32\\");
				strcat_s(exe_file_name,"bcdedit.exe");
				strcpy_s(parameters,"/deletevalue safeboot");
				SHELLEXECUTEINFO shExecInfo;
				shExecInfo.cbSize = sizeof(SHELLEXECUTEINFO);
				shExecInfo.fMask = NULL;
				shExecInfo.hwnd = GetForegroundWindow();
				shExecInfo.lpVerb = "runas";
				shExecInfo.lpFile = exe_file_name;
				shExecInfo.lpParameters = parameters;
				shExecInfo.lpDirectory = NULL;
				shExecInfo.nShow = SW_HIDE;
				shExecInfo.hInstApp = NULL;
				ShellExecuteEx(&shExecInfo);
			}
#endif
		}
}

void UltraVNCService::Restore_after_reboot()
{
	//If we are running !normal mode
	//disable boot.ini /safemode:network
	//disable safeboot service
	if (GetSystemMetrics(SM_CLEANBOOT) != 0)
	{
		Restore_safemode();
		DeleteServiceSafeBootKey();
	}
}

void UltraVNCService::disconnect_remote_sessions()
{
	typedef BOOLEAN(WINAPI* pWinStationConnect) (HANDLE, ULONG, ULONG, PCWSTR, ULONG);
	// don't kick rdp off if there's still an active session
	if (IsAnyRDPSessionActive())
		return;
	HMODULE hlibwinsta = LoadLibraryEx("winsta.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
	pWinStationConnect WinStationConnectF = NULL;
	if (hlibwinsta)
		WinStationConnectF = (pWinStationConnect)GetProcAddress(hlibwinsta, "WinStationConnectW");
	if (WinStationConnectF != NULL) {
		DWORD ID = WTSGetActiveConsoleSessionId();
		WinStationConnectF(0, 0, ID, L"", 0);
		// sleep to allow the system to finish the connect/disconnect process. If we don't
		// then the workstation won't get locked every time.
		ULONGLONG deadline = GetTickCount64() + 3000;
		while (!stopRequested) {
			ULONGLONG now = GetTickCount64();
			if (now >= deadline)
				break;
			WaitForSingleObject(serviceWake, static_cast<DWORD>(deadline - now));
		}
		if (!LockWorkStation()) {
			char msg[1024];
			sprintf_s(msg, "LockWorkstation failed with error 0x%0lX", GetLastError());
			::OutputDebugString(msg);
		}
	}
	if (!restartOrStop())
		WaitForSingleObject(serviceWake, 3000);
	if (hlibwinsta)
		FreeLibrary(hlibwinsta);
}

bool UltraVNCService::IsAnyRDPSessionActive()
{
	WTS_SESSION_INFO* pSessions = 0;
	DWORD   nSessions(0);
	DWORD   rdpSessionExists = false;

	typedef BOOL(WINAPI* pfnWTSEnumerateSessions)(HANDLE, DWORD, DWORD, PWTS_SESSION_INFO*, DWORD*);
	typedef VOID(WINAPI* pfnWTSFreeMemory)(PVOID);

	helper::DynamicFn<pfnWTSEnumerateSessions> pWTSEnumerateSessions("wtsapi32", "WTSEnumerateSessionsA");
	helper::DynamicFn<pfnWTSFreeMemory> pWTSFreeMemory("wtsapi32", "WTSFreeMemory");

	if (pWTSEnumerateSessions.isValid() && pWTSFreeMemory.isValid())
		if ((*pWTSEnumerateSessions)(WTS_CURRENT_SERVER_HANDLE, 0, 1, &pSessions, &nSessions)) {
			for (DWORD i(0); i < nSessions && !rdpSessionExists; ++i) {
				if ((_stricmp(pSessions[i].pWinStationName, "Console") != 0) &&
					(pSessions[i].State == WTSActive ||
						pSessions[i].State == WTSShadow ||
						pSessions[i].State == WTSConnectQuery
						))
					rdpSessionExists = true;
			}
			(*pWTSFreeMemory)(pSessions);
		}
	return rdpSessionExists ? true : false;
}


int UltraVNCService::createWinvncExeCall(bool preconnect, bool rdpselect)
{
	char exe_file_name[MAX_PATH];
	DWORD len = GetModuleFileName(0, exe_file_name, MAX_PATH);
	if (len == 0 || len == MAX_PATH)
		return -1;
	if (_snprintf_s(app_path, sizeof(app_path), _TRUNCATE, "\"%s\" -config \"%s\"%s%s",
		exe_file_name, UltraVNCService::inifile,
		preconnect ? " -preconnect" : "",
		rdpselect ? " -service_rdp_run" : " -service_run") < 0)
		return -1;
	return 0;
}


static void reportWorkerError(const char* message, DWORD pid)
{
	HANDLE source = RegisterEventSource(NULL, NXVNC_SERVICE_NAME);
	if (source) {
		char detail[256];
		sprintf_s(detail, "%s (worker PID %lu).", message, pid);
		const char* strings[] = { detail };
		ReportEvent(source, EVENTLOG_ERROR_TYPE, 0, 1, NULL, 1, 0, strings, NULL);
		DeregisterEventSource(source);
	}
}

void UltraVNCService::endWorker(HANDLE workerEvent)
{
	HANDLE process = ProcessInfo.hProcess;
	if (process && WaitForSingleObject(process, 0) != WAIT_OBJECT_0) {
		SetEvent(workerEvent);
		DWORD result = WaitForSingleObject(process, 15000);
		if (result == WAIT_TIMEOUT) {
			if (TerminateProcess(process, ERROR_PROCESS_ABORTED))
				reportWorkerError("Worker did not respond to shutdown and was forcibly terminated", ProcessInfo.dwProcessId);
			// TerminateProcess is asynchronous. A failed call can also race a normal exit.
			result = WaitForSingleObject(process, 5000);
		}
		if (result != WAIT_OBJECT_0) {
			// Never launch a second worker or tell SCM we stopped with a live worker.
			// Fail the own-process service so SCM can recover it via the cold start path.
			reportWorkerError("Could not confirm worker exit", ProcessInfo.dwProcessId);
			ExitProcess(ERROR_PROCESS_ABORTED);
		}
	}
	if (process)
		CloseHandle(process);
	if (ProcessInfo.hThread)
		CloseHandle(ProcessInfo.hThread);
	ProcessInfo = {};
}

DWORD UltraVNCService::monitorSessions(bool coldStart)
{
	if (coldStart)
		wait_for_existing_process();
	if (stopRequested)
		return NO_ERROR;

	// An apply during teardown is covered by these reads. One arriving during
	// or after the reads must cause another pass, even if its wake is consumed.
	applyPending = false;
	bool rdpMode = iniFileService.ReadInt("admin", "rdpmode", 0) != 0;
	kickrdp = iniFileService.ReadInt("admin", "kickrdp", 0);
	clearConsole = iniFileService.ReadInt("admin", "clearconsole", 0) != 0;
	int retries = 0;
	DWORD workerSession = 0;
	bool selected = false;

	HANDLE workerEvent = CreateEvent(NULL, FALSE, FALSE, NXVNC_EVENT_SESSION);
	HANDLE hEndSessionEvent = CreateEvent(NULL, FALSE, FALSE, NXVNC_EVENT_END_SESSION);
	HANDLE cad = CreateEvent(NULL, FALSE, FALSE, NXVNC_EVENT_CAD);
	HANDLE preconnect = CreateEvent(NULL, FALSE, FALSE, NXVNC_EVENT_PRECONNECT);
	HANDLE mapping = CreateFileMapping(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(int), NXVNC_MAPPING_PRECONNECT);
	int* selection = mapping ? static_cast<int*>(MapViewOfFile(mapping, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, 0)) : nullptr;
	HANDLE events[] = { serviceWake, hEndSessionEvent, cad, preconnect };
	DWORD error = NO_ERROR;
	if (!workerEvent || !hEndSessionEvent || !cad || (rdpMode && (!preconnect || !selection)))
		error = ERROR_INVALID_HANDLE;

	if (coldStart && !restartOrStop() && error == NO_ERROR)
		WaitForSingleObject(serviceWake, 3000);

	while (error == NO_ERROR && !restartOrStop()) {
		if (disconnectPending.exchange(false)) {
			disconnect_remote_sessions();
			continue;
		}
		DWORD event = WaitForMultipleObjects(rdpMode ? 4 : 3, events, FALSE, 1000);
		if (event == WAIT_FAILED) {
			error = GetLastError();
			break;
		}
		if (event == WAIT_OBJECT_0 + 1 || restartOrStop())
			break;

		switch (event) {
		case WAIT_OBJECT_0:
			// Auto-reset wake. Only the flags determine what is pending.
			break;

		case WAIT_OBJECT_0 + 3:
		{
			DWORD requestedSession = *selection;
			endWorker(workerEvent);
			// Keep the one-second settling delay even when the console is already available.
			for (int i = 0; i < 11 && !restartOrStop(); ++i) {
				DWORD consoleSession = WTSGetActiveConsoleSessionId();
				WaitForSingleObject(serviceWake, 1000);
				if (consoleSession != 0xFFFFFFFF)
					break;
			}
			if (!restartOrStop() && LaunchProcessWin(requestedSession, false, true, workerEvent, retries)) {
				workerSession = requestedSession;
				selected = true;
			}
			break;
		}

		case WAIT_OBJECT_0 + 2:
		{
			typedef VOID(WINAPI* SendSas)(BOOL asUser);
			HINSTANCE Inst = LoadLibraryEx("sas.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
			SendSas sendSas = (SendSas)GetProcAddress(Inst, "SendSAS");
			if (sendSas)
				sendSas(FALSE);
			else {
				char path[MAX_PATH];
				DWORD length = GetModuleFileName(NULL, path, MAX_PATH);
				char* name = length && length < MAX_PATH ? strrchr(path, '\\') : nullptr;
				if (name && strcpy_s(name + 1, MAX_PATH - (name + 1 - path), "cad.exe") == 0)
					(void)ShellExecute(GetDesktopWindow(), "open", path, "", 0, SW_SHOWNORMAL);
			}
			if (Inst)
				FreeLibrary(Inst);
			break;
		}

		case WAIT_TIMEOUT:
		{
			bool useRdp = rdpMode && IsAnyRDPSessionActive();
			DWORD session = useRdp ? 0 : WTSGetActiveConsoleSessionId();
			if (ProcessInfo.hProcess) {
				bool changed = useRdp ? (selected && !IsSessionStillActive(workerSession)) : (workerSession != session);
				if (changed || WaitForSingleObject(ProcessInfo.hProcess, 0) != WAIT_TIMEOUT)
					goto finished; // Re-read settings for the next worker.
			} else if (session != 0xFFFFFFFF && !restartOrStop()) {
				if (LaunchProcessWin(session, useRdp, false, workerEvent, retries)) {
					workerSession = session;
					selected = false;
				}
			}
			break;
		}
		}
	}

finished:
	endWorker(workerEvent);
	if (workerEvent)
		CloseHandle(workerEvent);
	if (cad)
		CloseHandle(cad);
	if (preconnect)
		CloseHandle(preconnect);
	if (hEndSessionEvent)
		CloseHandle(hEndSessionEvent);
	if (selection)
		UnmapViewOfFile(selection);
	if (mapping)
		CloseHandle(mapping);
	return error;
}

BOOL UltraVNCService::LaunchProcessWin(DWORD dwSessionId, bool preconnect, bool rdpselect, HANDLE workerEvent, int& counter)
{
	if (restartOrStop() || createWinvncExeCall(preconnect, rdpselect) != 0)
		return FALSE;

	char desktop[] = "Winsta0\\Default";
	STARTUPINFO startup{};
	startup.wShowWindow = SW_SHOW;
	startup.lpDesktop = desktop;
	startup.cb = sizeof(startup);
	SetTBCPrivileges();
	HANDLE token = NULL;
	if (!GetSessionUserTokenWin(&token, dwSessionId))
		return FALSE;

	PVOID environment = NULL;
	DWORD flags = DETACHED_PROCESS;
	if (CreateEnvironmentBlock(&environment, token, FALSE))
		flags |= CREATE_UNICODE_ENVIRONMENT;

	PROCESS_INFORMATION worker{};
	BOOL launched = FALSE;
	if (ResetEvent(workerEvent) && !restartOrStop()) {
		launched = CreateProcessAsUser(token, NULL, app_path, NULL, NULL, FALSE, flags,
			environment, NULL, &startup, &worker);
		if (launched) {
			counter = 0;
		} else if (GetLastError() == ERROR_PIPE_NOT_CONNECTED && !restartOrStop()) {
			if (kickrdp == 1) {
				if (++counter > 3) {
					typedef BOOLEAN(WINAPI* pWinStationConnect) (HANDLE, ULONG, ULONG, PCWSTR, ULONG);
					HMODULE hlibwinsta = LoadLibraryEx("winsta.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
					if (hlibwinsta) {
						auto connect = (pWinStationConnect)GetProcAddress(hlibwinsta, "WinStationConnectW");
						if (connect) {
							connect(0, 0, WTSGetActiveConsoleSessionId(), L"", 0);
							LockWorkStation();
						}
						FreeLibrary(hlibwinsta);
					}
					if (!restartOrStop())
						WaitForSingleObject(serviceWake, 3000);
				}
			} else if (ResetEvent(workerEvent) && !restartOrStop()) {
				worker = {};
				launched = CreateRemoteSessionProcess(dwSessionId, true, token, NULL, app_path,
					NULL, NULL, FALSE, flags, environment, NULL, &startup, &worker);
				counter = 0;
			}
		}
	}
	if (environment)
		DestroyEnvironmentBlock(environment);
	CloseHandle(token);
	if (launched) {
		if (!worker.hProcess) {
			reportWorkerError("No process handle returned for launched worker", worker.dwProcessId);
			ExitProcess(ERROR_INVALID_HANDLE);
		}
		ProcessInfo = worker;
	}
	return launched;
}

BOOL UltraVNCService::CreateRemoteSessionProcess(
	IN DWORD        dwSessionId,
	IN BOOL         bUseDefaultToken,
	IN HANDLE       hToken,
	IN LPCWSTR      lpApplicationName,
	IN LPSTR       A_lpCommandLine,
	IN LPSECURITY_ATTRIBUTES lpProcessAttributes,
	IN LPSECURITY_ATTRIBUTES lpThreadAttributes,
	IN BOOL bInheritHandles,
	IN DWORD dwCreationFlags,
	IN LPVOID lpEnvironment,
	IN LPCWSTR lpCurrentDirectory,
	IN LPSTARTUPINFO A_lpStartupInfo,
	OUT LPPROCESS_INFORMATION lpProcessInformation)
{
	if (restartOrStop())
		return false;
	WCHAR       lpCommandLine[APP_PATH_SIZE];
	STARTUPINFOW StartupInfo;
	if (MultiByteToWideChar(CP_ACP, 0, A_lpCommandLine, -1, lpCommandLine, APP_PATH_SIZE) == 0)
		return FALSE;
	ZeroMemory(&StartupInfo, sizeof(STARTUPINFOW));
	StartupInfo.wShowWindow = SW_SHOW;
	StartupInfo.lpDesktop = L"Winsta0\\Winlogon";
	StartupInfo.cb = sizeof(STARTUPINFOW);

	WCHAR           szWinStaPath[MAX_PATH];
	BOOL            bGetNPName = FALSE;
	WCHAR           szNamedPipeName[MAX_PATH] = L"";
	DWORD           dwNameLen;
	HINSTANCE       hInstWinSta;
	HANDLE          hNamedPipe;
	BOOL            bRet = FALSE;
	DWORD           cbReadBytes, cbWriteBytes;
	DWORD           dwEnvLen = 0;
	union { CPAU_PARAM      cpauData; BYTE            bDump[0x2000]; };
	CPAU_RET_PARAM  cpauRetData;
	DWORD                   dwUsedBytes = sizeof(cpauData);
	LPBYTE                  pBuffer = (LPBYTE)(&cpauData + 1);
	GetSystemDirectoryW(szWinStaPath, MAX_PATH);
	lstrcatW(szWinStaPath, L"\\winsta.dll");
	hInstWinSta = LoadLibraryW(szWinStaPath);

	if (hInstWinSta) {
		pWinStationQueryInformationW pfWinStationQueryInformationW = (pWinStationQueryInformationW)GetProcAddress(hInstWinSta, "WinStationQueryInformationW");
		if (pfWinStationQueryInformationW)
			bGetNPName = pfWinStationQueryInformationW(0, dwSessionId, 0x21, szNamedPipeName, sizeof(szNamedPipeName), &dwNameLen);
		FreeLibrary(hInstWinSta);
	}
	if (!bGetNPName || szNamedPipeName[0] == '\0')
		swprintf(szNamedPipeName, 260, L"\\\\.\\Pipe\\TerminalServer\\SystemExecSrvr\\%d", dwSessionId);

	do {
		hNamedPipe = CreateFileW(szNamedPipeName, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, 0);
		if (hNamedPipe == INVALID_HANDLE_VALUE) {
			if (GetLastError() == ERROR_PIPE_BUSY) {
				if (restartOrStop() || !WaitNamedPipeW(szNamedPipeName, 1000))
					return FALSE;
			}
			else
				return FALSE;
		}
	} while (hNamedPipe == INVALID_HANDLE_VALUE);

	memset(&cpauData, 0, sizeof(cpauData));
	cpauData.bInheritHandles = bInheritHandles;
	cpauData.bUseDefaultToken = bUseDefaultToken;
	cpauData.dwCreationFlags = dwCreationFlags;
	cpauData.dwProcessId = GetCurrentProcessId();
	cpauData.hToken = hToken;
	// The pipe takes byte offsets into cpauData in place of pointers; 0 means absent.
	bool marshalled = true;
	CPAU_PARAM* cpau = &cpauData;
	const DWORD dumpSize = sizeof(bDump);
	auto marshal = [&marshalled, &pBuffer, &dwUsedBytes, cpau, dumpSize](LPCWSTR text) {
		DWORD offset = MarshallString(text, cpau, dumpSize, &pBuffer, &dwUsedBytes);
		if (text && offset == 0)
			marshalled = false;
		return (LPWSTR)(ULONG_PTR)offset;
	};
	cpauData.lpApplicationName = marshal(lpApplicationName);
	cpauData.lpCommandLine = marshal(lpCommandLine);
	cpauData.StartupInfo = StartupInfo;
	cpauData.StartupInfo.lpDesktop = marshal(StartupInfo.lpDesktop);
	cpauData.StartupInfo.lpTitle = marshal(StartupInfo.lpTitle);
	if (!marshalled) {
		CloseHandle(hNamedPipe);
		return FALSE;
	}

	if (lpEnvironment) {
		if (dwCreationFlags & CREATE_UNICODE_ENVIRONMENT) {
			while ((dwEnvLen + dwUsedBytes <= sizeof(bDump))) {
				if (((LPWSTR)lpEnvironment)[dwEnvLen / 2] == '\0' && ((LPWSTR)lpEnvironment)[dwEnvLen / 2 + 1] == '\0') {
					dwEnvLen += 2 * sizeof(WCHAR);
					break;
				}
				dwEnvLen += sizeof(WCHAR);
			}
		}
		else {
			while (dwEnvLen + dwUsedBytes <= sizeof(bDump)) {
				if (((LPSTR)lpEnvironment)[dwEnvLen] == '\0' && ((LPSTR)lpEnvironment)[dwEnvLen + 1] == '\0') {
					dwEnvLen += 2;
					break;
				}
				dwEnvLen++;
			}
		}
		if (dwEnvLen + dwUsedBytes <= sizeof(bDump)) {
			memmove(pBuffer, lpEnvironment, dwEnvLen);
			cpauData.lpEnvironment = (LPVOID)dwUsedBytes;
			pBuffer += dwEnvLen;
			dwUsedBytes += dwEnvLen;
		}
		else
			cpauData.lpEnvironment = NULL;
	}
	else
		cpauData.lpEnvironment = NULL;
	cpauData.cbSize = dwUsedBytes;

	if (!restartOrStop() && WriteFile(hNamedPipe, &cpauData, cpauData.cbSize, &cbWriteBytes, NULL)) {
		WaitForSingleObject(serviceWake, 250);
		if (ReadFile(hNamedPipe, &cpauRetData, sizeof(cpauRetData), &cbReadBytes, NULL) && cbReadBytes == sizeof(cpauRetData)) {
			bRet = cpauRetData.bRetValue;
			if (bRet) {
				*lpProcessInformation = cpauRetData.ProcInfo;
				if (!lpProcessInformation->hProcess)
					lpProcessInformation->hProcess = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE, FALSE, lpProcessInformation->dwProcessId);
			} else
				SetLastError(cpauRetData.dwLastErr);
		}
	}
	if (!bRet && !restartOrStop())
		WaitForSingleObject(serviceWake, 5000);
	CloseHandle(hNamedPipe);
	return bRet;
}

DWORD UltraVNCService::MarshallString(LPCWSTR    pszText, LPVOID, DWORD  dwMaxSize, LPBYTE*
	ppNextBuf, DWORD* pdwUsedBytes)
{
	DWORD   dwOffset = *pdwUsedBytes;
	if (!pszText)
		return 0;
	DWORD   dwLen = (DWORD)(wcslen(pszText) + 1) * sizeof(WCHAR);
	if (*pdwUsedBytes + dwLen > dwMaxSize)
		return 0;
	memmove(*ppNextBuf, pszText, dwLen);
	*pdwUsedBytes += dwLen;
	*ppNextBuf += dwLen;
	return dwOffset;

}

BOOL UltraVNCService::get_winlogon_handle(OUT LPHANDLE  lphUserToken, DWORD mysessionID)
{
	BOOL   bResult = FALSE;
	HANDLE hProcess;
	HANDLE hTokenThis = NULL;
	DWORD ID_session = 0;
	ID_session = mysessionID;
	DWORD Id = 0;
	Id = Find_winlogon(ID_session);
	if (Id == -1)
		Id = GetwinlogonPid();

	hProcess = OpenProcess(PROCESS_ALL_ACCESS, FALSE, Id);
	if (hProcess) {
		OpenProcessToken(hProcess, TOKEN_ASSIGN_PRIMARY | TOKEN_ALL_ACCESS, &hTokenThis);
		bResult = DuplicateTokenEx(hTokenThis, TOKEN_ASSIGN_PRIMARY | TOKEN_ALL_ACCESS, NULL, SecurityImpersonation, TokenPrimary, lphUserToken);
		SetTokenInformation(*lphUserToken, TokenSessionId, &ID_session, sizeof(DWORD));
		CloseHandle(hTokenThis);
		CloseHandle(hProcess);
	}
	return bResult;
}

BOOL UltraVNCService::GetSessionUserTokenWin(OUT LPHANDLE  lphUserToken, DWORD mysessionID)
{
	BOOL   bResult = FALSE;
	if (lphUserToken != NULL) {
		bResult = get_winlogon_handle(lphUserToken, mysessionID);
	}
	return bResult;
}

DWORD UltraVNCService::GetwinlogonPid()
{
	DWORD dwExplorerLogonPid = 0;
	PROCESSENTRY32 procEntry;
	HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
	if (hSnap == INVALID_HANDLE_VALUE)
		return 0;

	procEntry.dwSize = sizeof(PROCESSENTRY32);
	if (!Process32First(hSnap, &procEntry)) {
		CloseHandle(hSnap);
		return 0;
	}

	do {
		if (_stricmp(procEntry.szExeFile, "winlogon.exe") == 0)
			dwExplorerLogonPid = procEntry.th32ProcessID;

	} while (!restartOrStop() && Process32Next(hSnap, &procEntry));
	CloseHandle(hSnap);
	return dwExplorerLogonPid;
}

DWORD UltraVNCService::Find_winlogon(DWORD SessionId)
{
	PWTS_PROCESS_INFO pProcessInfo = NULL;
	DWORD         ProcessCount = 0;
	DWORD         Id = -1;

	typedef BOOL(WINAPI* pfnWTSEnumerateProcesses)(HANDLE, DWORD, DWORD, PWTS_PROCESS_INFO*, DWORD*);
	typedef VOID(WINAPI* pfnWTSFreeMemory)(PVOID);

	helper::DynamicFn<pfnWTSEnumerateProcesses> pWTSEnumerateProcesses("wtsapi32", "WTSEnumerateProcessesA");
	helper::DynamicFn<pfnWTSFreeMemory> pWTSFreeMemory("wtsapi32", "WTSFreeMemory");

	if (pWTSEnumerateProcesses.isValid() && pWTSFreeMemory.isValid()) {
		if ((*pWTSEnumerateProcesses)(WTS_CURRENT_SERVER_HANDLE, 0, 1, &pProcessInfo, &ProcessCount)) {
			// dump each process description
			for (DWORD CurrentProcess = 0; CurrentProcess < ProcessCount; CurrentProcess++) {
				if (_stricmp(pProcessInfo[CurrentProcess].pProcessName, "winlogon.exe") == 0) {
					if (SessionId == pProcessInfo[CurrentProcess].SessionId) {
						Id = pProcessInfo[CurrentProcess].ProcessId;
						break;
					}
				}
			}
			(*pWTSFreeMemory)(pProcessInfo);
		}
	}
	return Id;
}


BOOL UltraVNCService::SetTBCPrivileges(VOID) {
	DWORD dwPID;
	HANDLE hProcess;
	HANDLE hToken;
	LUID Luid;
	TOKEN_PRIVILEGES tpDebug;
	dwPID = GetCurrentProcessId();
	if ((hProcess = OpenProcess(PROCESS_ALL_ACCESS, FALSE, dwPID)) == NULL)
		return FALSE;
	if (OpenProcessToken(hProcess, TOKEN_ALL_ACCESS, &hToken) == 0) {
		CloseHandle(hProcess);
		return FALSE;
	}
	if ((LookupPrivilegeValue(NULL, SE_TCB_NAME, &Luid)) == 0) {
		CloseHandle(hToken);
		CloseHandle(hProcess);
		return FALSE;
	}
	tpDebug.PrivilegeCount = 1;
	tpDebug.Privileges[0].Luid = Luid;
	tpDebug.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
	if ((AdjustTokenPrivileges(hToken, FALSE, &tpDebug, sizeof(tpDebug), NULL, NULL)) == 0) {
		CloseHandle(hToken);
		CloseHandle(hProcess);
		return FALSE;
	}
	if (GetLastError() != ERROR_SUCCESS) {
		CloseHandle(hToken);
		CloseHandle(hProcess);
		return FALSE;
	}
	CloseHandle(hToken);
	CloseHandle(hProcess);
	return TRUE;
}

void UltraVNCService::wait_for_existing_process()
{
	// A worker can outlive a service crash. Never overlap it on recovery.
	while (!stopRequested) {
		HANDLE previous = OpenEvent(EVENT_MODIFY_STATE, FALSE, NXVNC_EVENT_SESSION);
		if (!previous)
			break;
		SetEvent(previous);
		CloseHandle(previous);
		WaitForSingleObject(serviceWake, 1000);
	}
}

bool UltraVNCService::IsSessionStillActive(int ID)
{
	typedef BOOL(WINAPI* pfnWTSEnumerateSessions)(HANDLE, DWORD, DWORD, PWTS_SESSION_INFO*, DWORD*);;
	typedef VOID(WINAPI* pfnWTSFreeMemory)(PVOID);

	helper::DynamicFn<pfnWTSEnumerateSessions> pWTSEnumerateSessions("wtsapi32", "WTSEnumerateSessionsA");
	helper::DynamicFn<pfnWTSFreeMemory> pWTSFreeMemory("wtsapi32", "WTSFreeMemory");
	if (pWTSEnumerateSessions.isValid() && pWTSFreeMemory.isValid()) {
		WTS_SESSION_INFO* pSessions = 0;
		DWORD   nSessions(0);
		DWORD   rdpSessionExists = false;
		if ((*pWTSEnumerateSessions)(WTS_CURRENT_SERVER_HANDLE, 0, 1, &pSessions, &nSessions)) {
			for (DWORD i(0); i < nSessions && !rdpSessionExists; ++i) {
				//exclude console session
				if ((_stricmp(pSessions[i].pWinStationName, "Console") == 0) && (pSessions[i].SessionId == ID))
					rdpSessionExists = true;
				else if ((pSessions[i].SessionId == ID) && (pSessions[i].State == WTSActive || pSessions[i].State == WTSShadow || pSessions[i].State == WTSConnectQuery))
					rdpSessionExists = true;
			}
			(*pWTSFreeMemory)(pSessions);
		}
		return rdpSessionExists ? true : false;
	}
	return false;
}
