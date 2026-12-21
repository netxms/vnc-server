// This file is part of UltraVNC
// https://github.com/ultravnc/UltraVNC
// https://uvnc.com/
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// SPDX-FileCopyrightText: Copyright (C) 2002-2025 UltraVNC Team Members. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999-2002 Vdacc-VNC & eSVNC Projects. All Rights Reserved.
//


#include "winvnc.h"
#include "common/branding.h"
#include "vncserver.h"
#include "vncdesktop.h"
#include <string.h>
#include "vncOSVersion.h"

#if !defined(WM_DPICHANGED)
#define WM_DPICHANGED       0x02E0
#endif

int OSversion();
DWORD WINAPI InitWindowThread(LPVOID lpParam);

namespace {
LRESULT CALLBACK FilterLocalKeyboard(int code, WPARAM wParam, LPARAM lParam)
{
	if (code == HC_ACTION) {
		const auto* event = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
		if ((event->flags & LLKHF_INJECTED) == 0)
			return 1;
	}
	return CallNextHookEx(nullptr, code, wParam, lParam);
}

LRESULT CALLBACK FilterLocalMouse(int code, WPARAM wParam, LPARAM lParam)
{
	if (code == HC_ACTION) {
		const auto* event = reinterpret_cast<const MSLLHOOKSTRUCT*>(lParam);
		constexpr ULONG_PTR touchSignature = 0xFF515700;
		if ((event->dwExtraInfo & touchSignature) == touchSignature || (event->flags & LLMHF_INJECTED) == 0)
			return 1;
	}
	return CallNextHookEx(nullptr, code, wParam, lParam);
}
}

void vncDesktop::SetInputFilters(bool enabled)
{
	if (enabled) {
		if (m_keyboardFilter && m_mouseFilter)
			return;

		m_keyboardFilter = SetWindowsHookEx(WH_KEYBOARD_LL, FilterLocalKeyboard, hAppInstance, 0);
		if (m_keyboardFilter)
			m_mouseFilter = SetWindowsHookEx(WH_MOUSE_LL, FilterLocalMouse, hAppInstance, 0);
		if (m_keyboardFilter && m_mouseFilter)
			return;

		vnclog.Print(LL_INTERR, VNCLOG("Failed to install local input filters: %lu\n"), GetLastError());
	}
	if (m_keyboardFilter) {
		UnhookWindowsHookEx(m_keyboardFilter);
		m_keyboardFilter = nullptr;
	}
	if (m_mouseFilter) {
		UnhookWindowsHookEx(m_mouseFilter);
		m_mouseFilter = nullptr;
	}
}

void vncDesktop::ApplyInputFilterState()
{
	SetInputFilters(m_sinkOnDefaultDesktop && InputBlockRequested() && !m_nativeInputBlockActive);
}

void vncDesktop::PostInputFilterUpdate()
{
	if (HWND hwnd = Window())
		PostMessage(hwnd, WM_UPDATEINPUTFILTERS, 0, 0);
}

void
vncDesktop::ShutdownInitWindowthread()
{
	// Keep the sink window alive while capture restarts.
	m_onDefaultDesktop = false;
	vnclog.Print(LL_INTINFO, VNCLOG("ShutdownInitWindowthread \n"));
}

void
vncDesktop::StopInitWindowthread()
{
	//vndesktopthread is closing, all threads need to be stopped
	//else UltraVNC Server will stay running in background on exit
		m_onDefaultDesktop = false;
		if (InitWindowThreadh)
		{
			PostThreadMessage(pumpID, WM_QUIT, 0, 0);
			DWORD status=WaitForSingleObject(InitWindowThreadh,2000);
			if (status==WAIT_TIMEOUT)
			{
				vnclog.Print(LL_INTERR, VNCLOG("~vncDesktop::ERROR:  messageloop blocked \n"));
				// WE need to kill the thread to prevent a UltraVNC Server lock
				TerminateThread(InitWindowThreadh,0);
				CloseHandle(InitWindowThreadh);
				m_hwnd=NULL;
				InitWindowThreadh=NULL;
			}
			else
			{
				vnclog.Print(LL_INTERR, VNCLOG("~vncDesktop:: iniwindowthread proper closed \n"));
				CloseHandle(InitWindowThreadh);
				InitWindowThreadh=NULL;
			}
		}
		else
		{
			vnclog.Print(LL_INTINFO, VNCLOG("initwindowthread already closed \n"));
		}		
}

// False only when the sink window cannot start on the Default desktop. Other
// desktops have no sink on purpose.
bool
vncDesktop::StartInitWindowthread()
{
	// Check if the input desktop == Default desktop
	// The sink window stays on the Default desktop for clipboard and input filters.
	HDESK desktop = GetThreadDesktop(GetCurrentThreadId());
	DWORD dummy;
	char new_name[256];
	m_onDefaultDesktop = false;
	// Winlogon can release the native block during a desktop switch.
	m_nativeInputBlockActive = false;
	if (GetUserObjectInformation(desktop, UOI_NAME, &new_name, 256, &dummy))
	{
		if (strcmp(new_name,"Default")==0)
		{
			if (InitWindowThreadh==NULL)
			{
				ResetEvent(restart_event);
				InitWindowThreadh=CreateThread(NULL,0,InitWindowThread,this,0,&pumpID);
				DWORD status=WaitForSingleObject(restart_event,10000);
				if (status != WAIT_OBJECT_0 || Window() == NULL)
				{
					vnclog.Print(LL_INTINFO, VNCLOG("ERROR: initwindowthread failed to start \n"));
					if (InitWindowThreadh!=NULL)
					{
						// InitWindow returns after it fails; only a hung thread is terminated.
						if (WaitForSingleObject(InitWindowThreadh, status == WAIT_OBJECT_0 ? 5000 : 0) != WAIT_OBJECT_0)
							TerminateThread(InitWindowThreadh,0);
						CloseHandle(InitWindowThreadh);
						m_hwnd=NULL;
						InitWindowThreadh=NULL;
					}
					m_onDefaultDesktop=false;
					return false;
				}
			}
			else
			{
				// The existing sink is active again after a restart.
				m_onDefaultDesktop = true;
				PostInputFilterUpdate();
			}
		}
	}
	return true;
}

DWORD WINAPI
InitWindowThread(LPVOID lpParam)
{	
	vncDesktop *mydesk=(vncDesktop*)lpParam;
	mydesk->InitWindow();
	return 0;
}

////////////////////////////////////////////////////////////////////////////////
// Window procedure for the Desktop window
LRESULT CALLBACK
DesktopWndProc(HWND hwnd, UINT iMsg, WPARAM wParam, LPARAM lParam)
{
#ifndef _X64
	vncDesktop *_this = (vncDesktop*)GetWindowLong(hwnd, GWL_USERDATA);
#else
	vncDesktop *_this = (vncDesktop*)GetWindowLongPtr(hwnd, GWLP_USERDATA);
#endif
	/*#ifdef _DEBUG
										OutputDevMessage("Message %i",iMsg );
										//vnclog.Print(LL_INTERR, VNCLOG("%i  \n"),iMsg);
			#endif*/
	switch (iMsg)
	{
	case WM_CREATE:
		vnclog.Print(LL_INTERR, VNCLOG("wmcreate  \n"));
		break;
	case WM_TIMER:
		if (wParam == 110) {
			_this->m_buffer.m_cursor_shape_cleared = TRUE;
			KillTimer(hwnd, 110);
		}
		break;
	case WM_REQUESTMOUSESHAPE:
		SetTimer(hwnd, 110, 3000, NULL);
		break;
	case WM_UPDATEINPUTFILTERS:
		_this->ApplyInputFilterState();
		return 0;

	case WM_QUERYENDSESSION:
		return DefWindowProc(hwnd, iMsg, wParam, lParam);

	case WM_CLOSE:
		if (_this->m_hnextviewer!=NULL) ChangeClipboardChain(hwnd, _this->m_hnextviewer);
		_this->m_hnextviewer=NULL;
		DestroyWindow(hwnd);
		break;
	case WM_DESTROY:
		_this->m_onDefaultDesktop = false;
		_this->m_sinkOnDefaultDesktop = false;
		_this->SetInputFilters(false);
		if (_this->m_hnextviewer!=NULL) ChangeClipboardChain(hwnd, _this->m_hnextviewer);
		_this->m_hnextviewer=NULL;
		vnclog.Print(LL_INTERR, VNCLOG("WM_DESTROY\n"));
		PostQuitMessage(0); 
		break;
	case WM_SYSCOMMAND:
		// User has clicked an item on the tray menu
		switch (wParam)
		{
			case SC_MONITORPOWER:
				vnclog.Print(LL_INTINFO, VNCLOG("Monitor22 %i\n"),lParam);
		}
		vnclog.Print(LL_INTINFO, VNCLOG("Monitor3 %i %i\n"),wParam,lParam);
		return DefWindowProc(hwnd, iMsg, wParam, lParam);
	case WM_POWER:
	case WM_POWERBROADCAST:
		// User has clicked an item on the tray menu
		switch (wParam)
		{
			case SC_MONITORPOWER:
				vnclog.Print(LL_INTINFO, VNCLOG("Monitor222 %i\n"),lParam);
		}
		vnclog.Print(LL_INTINFO, VNCLOG("Power3 %i %i\n"),wParam,lParam);
		return DefWindowProc(hwnd, iMsg, wParam, lParam);

	case WM_COPYDATA:
        {
			PCOPYDATASTRUCT pMyCDS = (PCOPYDATASTRUCT) lParam;
			if (pMyCDS->dwData==112233)
			{
					DWORD mysize=pMyCDS->cbData;
					char mytext[1024];
					char *myptr;
					char split[4][6];
					strcpy_s(mytext,(LPCSTR)pMyCDS->lpData);
					myptr=mytext;
					for (DWORD j =0; j<(mysize/20);j++)
					{
						for (int i=0;i<4;i++)
							{
								strcpy_s(split[i],"     ");
								strncpy_s(split[i],myptr,4);
								myptr=myptr+5;
							}
						_this->UpdateFullScreen();
					}
			}
			//vnclog.Print(LL_INTINFO, VNCLOG("copydata\n"));
        }
			return 0;

	// GENERAL
	case WM_DPICHANGED:
		_this->m_screensize_changed = true;
	case WM_DISPLAYCHANGE:			
		// The display resolution is changing
		// We must kick off any clients since their screen size will be wrong
		// WE change the clients screensize, if they support it.
		vnclog.Print(LL_INTERR, VNCLOG("WM_DISPLAYCHANGE\n"));
		_this->m_displaychanged = true;
		return 0;

	case WM_SYSCOLORCHANGE:
	case WM_PALETTECHANGED:
		if (!_this->m_displaychanged)
		{
		// The palette colours have changed, so tell the server

		// Get the system palette
            // better to use the wrong colors than close the connection
		_this->SetPalette();

		// Update any palette-based clients, too
		_this->m_server->UpdatePalette();
		}
		return 0;

		// CLIPBOARD MESSAGES

	case WM_CHANGECBCHAIN:
		// The clipboard chain has changed - check our nextviewer handle
		if ((HWND)wParam == _this->m_hnextviewer)
			_this->m_hnextviewer = (HWND)lParam;
		else
			if (_this->m_hnextviewer != NULL) {
				// adzm - 2010-07 - Fix clipboard hangs
				// use SendNotifyMessage instead of SendMessage so misbehaving or hung applications
				// won't cause our thread to hang.
				SendNotifyMessage(_this->m_hnextviewer,
							WM_CHANGECBCHAIN,
							wParam, lParam);
			}

		return 0;

	case WM_DRAWCLIPBOARD:
		// adzm - 2010-07 - Fix clipboard hangs
		if (_this->m_onDefaultDesktop && !_this->m_settingClipboardViewer)
		{
			// The clipboard contents have changed
			if((GetClipboardOwner() != _this->Window()) &&
				//_this->m_initialClipBoardSeen &&
				_this->m_clipboard_active)
			{
				// adzm - 2010-07 - Extended clipboard
				{
					// only need a window when setting clipboard data
					std::lock_guard l(_this->m_update_lock);
					_this->m_server->UpdateClipTextEx(NULL);
				}
			}

			//_this->m_initialClipBoardSeen = TRUE;
		}

		if (_this->m_hnextviewer != NULL)
		{
			// adzm - 2010-07 - Fix clipboard hangs
			// Pass the message to the next window in clipboard viewer chain.

			// use SendNotifyMessage instead of SendMessage so misbehaving or hung applications
			// won't cause our thread to hang.
			return SendNotifyMessage(_this->m_hnextviewer, WM_DRAWCLIPBOARD, wParam, lParam);
		}

		return 0;

	default:
		return DefWindowProc(hwnd, iMsg, wParam, lParam);
	}
	return 0;
}
//////////////////////////////////////////////////////////////////////////////////////////

ATOM m_wndClass = INVALID_ATOM;

BOOL
vncDesktop::InitWindow()
{
	HDESK desktop;
	desktop = OpenInputDesktop(0, FALSE,
								DESKTOP_CREATEMENU | DESKTOP_CREATEWINDOW |
								DESKTOP_ENUMERATE | DESKTOP_HOOKCONTROL |
								DESKTOP_WRITEOBJECTS | DESKTOP_READOBJECTS |
								DESKTOP_SWITCHDESKTOP | GENERIC_WRITE
								);

	if (desktop == NULL)
		vnclog.Print(LL_INTERR, VNCLOG("InitWindow:OpenInputdesktop Error \n"));

	HDESK old_desktop = GetThreadDesktop(GetCurrentThreadId());
	DWORD dummy;

	char new_name[256];

	if (!GetUserObjectInformation(desktop, UOI_NAME, &new_name, 256, &dummy))
	{
		vnclog.Print(LL_INTERR, VNCLOG("InitWindow:!GetUserObjectInformation \n"));
	}

	if (!SetThreadDesktop(desktop))
	{
		vnclog.Print(LL_INTERR, VNCLOG("InitWindow:SelectHDESK:!SetThreadDesktop \n"));
	}
	
	ChangeWindowMessageFilter(WM_QUIT, MSGFLT_ADD);
	ChangeWindowMessageFilter(WM_SHUTDOWN, MSGFLT_ADD);

	if (m_wndClass == 0) {
		// Create the window class
		WNDCLASSEX wndclass;

		wndclass.cbSize			= sizeof(wndclass);
		wndclass.style			= 0;
		wndclass.lpfnWndProc	= &DesktopWndProc;
		wndclass.cbClsExtra		= 0;
		wndclass.cbWndExtra		= 0;
		wndclass.hInstance		= hAppInstance;
		wndclass.hIcon			= NULL;
		wndclass.hCursor		= NULL;
		wndclass.hbrBackground	= (HBRUSH) GetStockObject(WHITE_BRUSH);
		wndclass.lpszMenuName	= (const char *) NULL;
		wndclass.lpszClassName	= szDesktopSink;
		wndclass.hIconSm		= NULL;

		// Register it
		m_wndClass = RegisterClassEx(&wndclass);
		if (!m_wndClass) {
			vnclog.Print(LL_INTERR, VNCLOG("failed to register window class\n"));
			SetEvent(restart_event);
			return FALSE;
		}
	}

	// And create a window
	m_hwnd = CreateWindow(szDesktopSink,
				NXVNC_SERVICE_NAME,
				WS_OVERLAPPEDWINDOW,
				CW_USEDEFAULT,
				CW_USEDEFAULT,
				400, 200,
				NULL,
				NULL,
				hAppInstance,
				NULL);

	if (m_hwnd == NULL) {
		vnclog.Print(LL_INTERR, VNCLOG("failed to create sink window\n"));
		SetEvent(restart_event);
		return FALSE;
	}
	// Set the "this" pointer for the window
    helper::SafeSetWindowUserData(m_hwnd, (LONG_PTR)this);

	// Enable clipboard hooking
	// adzm - 2010-07 - Fix clipboard hangs
	m_settingClipboardViewer = true;
	m_hnextviewer = SetClipboardViewer(m_hwnd);
	m_settingClipboardViewer = false;

	HDESK sinkDesktop = GetThreadDesktop(GetCurrentThreadId());
	m_onDefaultDesktop = GetUserObjectInformation(sinkDesktop, UOI_NAME, new_name, sizeof(new_name), &dummy)
		&& strcmp(new_name, "Default") == 0;
	m_sinkOnDefaultDesktop = m_onDefaultDesktop.load();
	ApplyInputFilterState();

	MSG msg;
	SetEvent(restart_event);
	while (TRUE)
	{
		
		if (PeekMessage(&msg,NULL,0,0,PM_REMOVE))
		{

			if (msg.message==WM_QUIT || fShutdownOrdered)
				{
					DestroyWindow(m_hwnd);
					SetEvent(trigger_events[QuitEvent]);
					break;
				}
			else if (msg.message==WM_SHUTDOWN)
				{
					DestroyWindow(m_hwnd);
					break;
				}
			else
				{
					TranslateMessage(&msg);
					DispatchMessage(&msg);
				}
		}
		else WaitMessage();
	}
	SetThreadDesktop(old_desktop);
    CloseDesktop(desktop);
	m_hwnd = NULL;
	return TRUE;
}