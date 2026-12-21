// This file is part of UltraVNC
// https://github.com/ultravnc/UltraVNC
// https://uvnc.com/
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// SPDX-FileCopyrightText: Copyright (C) 2002-2025 UltraVNC Team Members. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999-2002 Vdacc-VNC & eSVNC Projects. All Rights Reserved.
//


// System headers
#include <assert.h>
#include "stdhdrs.h"

// Custom headers
//#include <WinAble.h>
#include "winvnc.h"
#include "vncserver.h"
#include "vnckeymap.h"
#include "rfbRegion.h"
#include "rfbRect.h"
#include "vncdesktop.h"

#include "mmsystem.h" // sf@2002
#include "vncdesktopthread.h"
#include "common/win32_helpers.h"
#include <algorithm>

void
vncDesktop::Checkmonitors()
{
	monitor found[MULTI_MON_ALL + 1]{};
	int count = 0;
	DISPLAY_DEVICE dd;
	ZeroMemory(&dd, sizeof(dd));
	dd.cb = sizeof(dd);
	for (int i = 0; EnumDisplayDevicesA(NULL, i, &dd, 0); i++) {
		if (!(dd.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP) || (dd.StateFlags & DISPLAY_DEVICE_MIRRORING_DRIVER))
			continue;
		DEVMODE devMode;
		devMode.dmSize = sizeof(DEVMODE);
		devMode.dmDriverExtra = 0;
		if (!EnumDisplaySettings(dd.DeviceName, ENUM_CURRENT_SETTINGS, &devMode))
			continue;
		monitor& m = found[count];
		m.offsetx = devMode.dmPosition.x;
		m.offsety = devMode.dmPosition.y;
		m.Width = devMode.dmPelsWidth;
		m.Height = devMode.dmPelsHeight;
		m.Depth = devMode.dmBitsPerPel;
		strcpy_s(m.DeviceName, dd.DeviceName);
		if ((dd.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) && count > 0)
			std::rotate(found, found + count, found + count + 1);
		count++;
	}
	monitor& all = found[MULTI_MON_ALL];
	all.offsetx = GetSystemMetrics(SM_XVIRTUALSCREEN);
	all.offsety = GetSystemMetrics(SM_YVIRTUALSCREEN);
	all.Width = GetSystemMetrics(SM_CXVIRTUALSCREEN);
	all.Height = GetSystemMetrics(SM_CYVIRTUALSCREEN);
	if (count == 0) {
		// Hotplug in progress: capture the virtual screen until WM_DISPLAYCHANGE.
		found[MULTI_MON_PRIMARY] = all;
		count = 1;
	}
	all.Depth = found[MULTI_MON_PRIMARY].Depth;

	std::lock_guard<std::mutex> lock(m_selectionLock);
	memcpy(mymonitor, found, sizeof(found));
	nr_monitors = count;
}

int
vncDesktop::FindMonitor(const MonitorSelection& selection) const
{
	if (selection.all)
		return MULTI_MON_ALL;
	for (int i = 0; i < nr_monitors; i++)
		if (selection.device == mymonitor[i].DeviceName)
			return i;
	return MULTI_MON_PRIMARY;
}

MonitorSelection
vncDesktop::SelectionOf(int index) const
{
	MonitorSelection selection;
	selection.all = index == MULTI_MON_ALL;
	if (!selection.all)
		selection.device = mymonitor[index].DeviceName;
	return selection;
}

MonitorSelection
vncDesktop::RequestedSelection()
{
	std::lock_guard<std::mutex> lock(m_selectionLock);
	return m_requestedSelection;
}

void
vncDesktop::SelectAllMonitors(bool all)
{
	std::lock_guard<std::mutex> lock(m_selectionLock);
	m_requestedSelection = MonitorSelection();
	m_requestedSelection.all = all;
}

void
vncDesktop::SetMonitor(int nbr)
{
	std::lock_guard<std::mutex> lock(m_selectionLock);
	if (nbr == MULTI_MON_ALL || (nbr >= 0 && nbr < nr_monitors))
		m_requestedSelection = SelectionOf(nbr);
}

// Cycles the primary, each other monitor, then all monitors.
void
vncDesktop::SetSW(int x, int y)
{
	if (x > 5 || y > 5 || x <= -5 || y <= -5)
		return;
	std::lock_guard<std::mutex> lock(m_selectionLock);
	if (m_requestedSelection.all) {
		m_requestedSelection = SelectionOf(MULTI_MON_PRIMARY);
		return;
	}
	const int next = FindMonitor(m_requestedSelection) + 1;
	m_requestedSelection = SelectionOf(next < nr_monitors ? next : MULTI_MON_ALL);
}
