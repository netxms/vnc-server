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
#include "winvnc.h"
#include "vncserver.h"
#include "rfbRegion.h"
#include "rfbRect.h"
#include "vncdesktop.h"



rfb::Rect vncDesktop::GetSize()
{
	m_SWOffsetx = 0;
	m_SWOffsety = 0;
	return rfb::Rect(0, 0, m_scrinfo.framebufferWidth, m_scrinfo.framebufferHeight);
}

void
vncDesktop::SetCaptureArea(int x, int y, int width, int height)
{
	m_ScreenOffsetx = x;
	m_ScreenOffsety = y;
	m_bmrect = rfb::Rect(0, 0, width, height);
	m_SWOffsetx = 0;
	m_SWOffsety = 0;
	m_Cliprect = m_bmrect;
}
