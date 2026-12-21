// This file is part of UltraVNC
// https://github.com/ultravnc/UltraVNC
// https://uvnc.com/
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// SPDX-FileCopyrightText: Copyright (C) 2002-2025 UltraVNC Team Members. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999-2002 Vdacc-VNC & eSVNC Projects. All Rights Reserved.
//


#if !defined(_WINVNC_VNCDESKTOPTHREAD)
#define _WINVNC_VNCDESKTOPTHREAD
#include "stdhdrs.h"
#include "vncserver.h"
#include "vnckeymap.h"
#include "vncdesktop.h"
#include "mmsystem.h"
#include "CpuUsage.h"
#include <thread>
#include <system_error>

extern bool g_DesktopThread_running;

class vncDesktopThread
{
public:
	vncDesktopThread() {
		g_DesktopThread_running=true;

		cpuUsage=0;
		MIN_UPDATE_INTERVAL=33;
		MIN_UPDATE_INTERVAL_MAX=500;
		MIN_UPDATE_INTERVAL_MIN=33;
		// replaced by macpu ini setting
		//MAX_CPU_USAGE=20;
		monitor_sleep_timer=0;
	};
	virtual ~vncDesktopThread() {
		g_DesktopThread_running=false;
	};
	void join() { m_thread.join(); }
private:
	void update_app_lockout();
	bool handle_display_change(rfb::Region2D& rgncache, rfb::SimpleUpdateTracker& clipped_updates, rfb::ClippedUpdateTracker& updates);
	int framecounter;
	// Set by a full-screen request: the next check compares every pixel, so a
	// joining viewer gets current content even where sampling would miss a change
	bool m_exact_check_pending;

public:
	virtual BOOL Init(vncDesktop *desktop, vncServer *server);
	virtual void run();
	virtual void ReturnVal(DWORD result);
	vncDesktop *m_desktop;
	bool looping;
	rfb::Point oldcursorpos;

protected:
	vncServer *m_server;
	std::thread m_thread;

	std::mutex m_returnLock;
	std::condition_variable m_returnsig;
	DWORD m_return;
	BOOL m_returnset;
	bool lastsend;
	bool XRichCursorEnabled;

	CProcessorUsage usage;
	short cpuUsage;
	DWORD MIN_UPDATE_INTERVAL;
	DWORD MIN_UPDATE_INTERVAL_MAX;
	DWORD MIN_UPDATE_INTERVAL_MIN;
	//DWORD MAX_CPU_USAGE;
	// The input desktop is a secure desktop that winvnc, as an application, cannot capture.
	bool m_appLockout = false;
	bool initialupdate;
	DWORD monitor_sleep_timer;

};
#endif