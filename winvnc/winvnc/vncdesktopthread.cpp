// This file is part of UltraVNC
// https://github.com/ultravnc/UltraVNC
// https://uvnc.com/
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// SPDX-FileCopyrightText: Copyright (C) 2002-2025 UltraVNC Team Members. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999-2002 Vdacc-VNC & eSVNC Projects. All Rights Reserved.
//


#include "vncdesktopthread.h"
#include "common/branding.h"
#include "vncOSVersion.h"
#include "SettingsManager.h"
#include "LayeredWindows.h"
#include <algorithm>

bool g_DesktopThread_running;
bool PreConnect = false;

inline bool
ClipRect(int *x, int *y, int *w, int *h,
	    int cx, int cy, int cw, int ch) {
  if (*x < cx) {
    *w -= (cx-*x);
    *x = cx;
  }
  if (*y < cy) {
    *h -= (cy-*y);
    *y = cy;
  }
  if (*x+*w > cx+cw) {
    *w = (cx+cw)-*x;
  }
  if (*y+*h > cy+ch) {
    *h = (cy+ch)-*y;
  }
  return (*w>0) && (*h>0);
}

BOOL
vncDesktopThread::Init(vncDesktop *desktop, vncServer *server)
{
	// Save the server pointer
	framecounter = 0;
	m_exact_check_pending = false;
	m_server = server;
	m_desktop = desktop;
	m_returnset = FALSE;
	try {
		m_thread = std::thread(&vncDesktopThread::run, this);
	}
	catch (const std::system_error& e) {
		vnclog.Print(LL_INTERR, VNCLOG("failed to start desktop thread: %s\n"), e.what());
		return ERROR_DESKTOP_NO_DESKTOPTHREAD;
	}
	// Wait for the thread to let us know if it failed to init
	{
		std::unique_lock l(m_returnLock);
		m_returnsig.wait(l, [this] { return m_returnset; });
	}
	if (m_return!=0) 
    {
        g_DesktopThread_running=false;
    }
	return m_return;
}

void
vncDesktopThread::ReturnVal(DWORD result)
{
	std::lock_guard l(m_returnLock);
	m_returnset = TRUE;
	m_return = result;
	m_returnsig.notify_one();
}

static int old_inputDesktopSelected;
// Sampled right before the source is chosen: handle_display_change can sleep and
// restart in between. Leaving the lockout restarts capture on the next pass.
void vncDesktopThread::update_app_lockout()
{
	const int inputDesktopSelected = desktopSelector::InputDesktopSelected();
	m_appLockout = inputDesktopSelected == 2;
	if (inputDesktopSelected == 1 && old_inputDesktopSelected == 2)
		m_desktop->m_displaychanged = true;
	old_inputDesktopSelected = inputDesktopSelected;
}

bool vncDesktopThread::handle_display_change(rfb::Region2D& rgncache, rfb::SimpleUpdateTracker& clipped_updates, rfb::ClippedUpdateTracker& updates)
{
	// Taken before Checkmonitors, so a change during the restart stays pending.
	const bool display_changed = m_desktop->m_displaychanged.exchange(false);
	const MonitorSelection requested = m_desktop->RequestedSelection();
	const bool selection_changed = requested != m_desktop->m_selection;
	if (display_changed ||
		desktopSelector::InputDesktopSelected()==0 ||							//handle logon and screensaver desktops
		selection_changed) {
		// We need to wait until viewer has send if he support Size changes
		if (!m_server->All_clients_initialalized()) {
					Sleep(30);
					vnclog.Print(LL_INTERR, VNCLOG("Wait for viewer init \n"));
		}
		//logging
		if (display_changed)
			vnclog.Print(LL_INTERR, VNCLOG("++++Screensize changed \n"));
		if (selection_changed)
			vnclog.Print(LL_INTERR, VNCLOG("monitor switch to %s\n"), requested.all ? "all" : requested.device.c_str());
		if (desktopSelector::InputDesktopSelected()==0)
			vnclog.Print(LL_INTERR, VNCLOG("++++InputDesktopSelected \n"));
				
		BOOL monitor_changed=false;
		rfbServerInitMsg oldscrinfo;
		//*******************************************************
		// Lock Buffers from here
		//*******************************************************
		{
			if (XRichCursorEnabled) m_server->UpdateCursorShape();
			/// We lock all buffers,,and also back the client thread update mechanism
			std::lock_guard l(m_desktop->m_update_lock);
			// We remove all queue updates from the tracker
			m_server->Clear_Update_Tracker();
			// Also clear the current updates
			rgncache.clear();
			// Also clear the copy_rect updates
			clipped_updates.clear();
			// TESTTESTTEST
			// Are all updates cleared....old updates could generate bounding errors
			// any other queues to clear? Yep cursor positions
			m_desktop->m_cursorpos.tl.x=0;
			m_desktop->m_cursorpos.tl.y=0;
			m_desktop->m_cursorpos.br.x=0;
			m_desktop->m_cursorpos.br.y=0;
			//keep a copy of the old screen size, so we can check for changes later on
			oldscrinfo = m_desktop->m_scrinfo;
			// The switch check and InitBitmap use this one snapshot. A later change raises
			// WM_DISPLAYCHANGE again.
			m_desktop->Checkmonitors();

				BOOL clients_support_resize = m_server->AnyClientSupportsResize();
				if (selection_changed) {
					const monitor& target = m_desktop->mymonitor[m_desktop->FindMonitor(requested)];
					monitor_changed = clients_support_resize ||
						(target.Width == oldscrinfo.framebufferWidth && target.Height == oldscrinfo.framebufferHeight);
					if (!monitor_changed) {
						vnclog.Print(LL_INTERR, VNCLOG("monitor switch rejected, no viewer supports a size change\n"));
						std::lock_guard<std::mutex> lock(m_desktop->m_selectionLock);
						if (m_desktop->m_requestedSelection == requested)
							m_desktop->m_requestedSelection = m_desktop->m_selection;
					}
				}

				//*******************************************************
				// Reinitialize buffers,color, etc
				//*******************************************************
				if (desktopSelector::InputDesktopSelected()==0 || display_changed || monitor_changed) {
						// Restart the bitmap and sink state
						vnclog.Print(LL_INTERR, VNCLOG("m_desktop->Shutdown"));
						if (monitor_changed)
							m_desktop->m_selection = requested;
						// The exit path closes block acquisition, then kills the clients.
						if (!m_desktop->Shutdown()) {
							vnclog.Print(LL_INTERR, VNCLOG("Shutdown failed\n"));
							return false;
						}					
                        Sleep(1000);
						vnclog.Print(LL_INTERR, VNCLOG("m_desktop->Startup"));
						if (m_desktop->Startup() != 0) {
							vnclog.Print(LL_INTERR, VNCLOG("Startup failed\n"));
							SetEvent(m_desktop->restart_event);
							return false;
						}

						m_server->SetScreenOffset(m_desktop->m_ScreenOffsetx, m_desktop->m_ScreenOffsety, m_desktop->SingleDisplay());
						// The back buffer can keep the previous area's pixels at the same size.
						m_exact_check_pending = true;
						initialupdate = false;
					}
					//*******************************************************
					// end reinit
					//*******************************************************

					if ((m_desktop->m_scrinfo.framebufferWidth != oldscrinfo.framebufferWidth) ||
							(m_desktop->m_scrinfo.framebufferHeight != oldscrinfo.framebufferHeight)) {
						m_desktop->m_screensize_changed = true;
						vnclog.Print(LL_INTINFO, VNCLOG("SCR: new screen format %dx%dx%d\n"),
								m_desktop->m_scrinfo.framebufferWidth,
								m_desktop->m_scrinfo.framebufferHeight,
								m_desktop->m_scrinfo.format.bitsPerPixel);
					}

					//****************************************************************************
					//************* SCREEN SIZE CHANGED 
					//****************************************************************************

					if (m_desktop->m_screensize_changed) {
							vnclog.Print(LL_INTERR, VNCLOG("Size changed\n"));
							POINT CursorPos;
							GetCursorPos(&CursorPos);
							CursorPos.x -= m_desktop->m_ScreenOffsetx;
							CursorPos.y -= m_desktop->m_ScreenOffsety;
							m_desktop->m_cursorpos.tl = CursorPos;
							m_desktop->m_cursorpos.br = rfb::Point(GetSystemMetrics(SM_CXCURSOR),
							GetSystemMetrics(SM_CYCURSOR)).translate(CursorPos);
							m_server->SetBufferOffset(m_desktop->m_SWOffsetx,m_desktop->m_SWOffsety);
							// Adjust the UpdateTracker clip region
							updates.set_clip_region(m_desktop->m_Cliprect);
						}
					if (m_desktop->m_screensize_changed || monitor_changed)
						m_desktop->m_buffer.ClearCache();

					InvalidateRect(NULL,NULL,TRUE);
					rgncache.assign_union(rfb::Region2D(m_desktop->m_Cliprect));
					
					if (memcmp(&m_desktop->m_scrinfo.format, &oldscrinfo.format, sizeof(rfbPixelFormat)) != 0)
						{
							vnclog.Print(LL_INTERR, VNCLOG("Format changed\n"));
							m_server->UpdatePalette();
							m_server->UpdateLocalFormat(true); // Must have the update lock
						}

					if (m_desktop->m_screensize_changed)
						{
							m_desktop->m_screensize_changed = false;
							if (clients_support_resize)
								m_server->SetNewSWSize(m_desktop->m_bmrect.br.x, m_desktop->m_bmrect.br.y, FALSE);//changed no lock ok
							m_server->SetScreenOffset(m_desktop->m_ScreenOffsetx, m_desktop->m_ScreenOffsety, m_desktop->SingleDisplay());// no lock ok							
						}
			}// end lock
	}

	return true;
}

DWORD WINAPI ThreadCheckCursorUpdates(LPVOID lpParam)
{
	vncDesktopThread *dt = (vncDesktopThread *)lpParam;
	POINT cursorpos;
	HCURSOR lastcursor = NULL;
	while (dt->looping)
	{
		bool wake = GetCursorPos(&cursorpos) && ((cursorpos.x != dt->oldcursorpos.x) || (cursorpos.y != dt->oldcursorpos.y));
		// An application can change the cursor shape a moment after the pointer
		// stopped (e.g. Excel's move cursor at a cell border). Wake the desktop
		// thread on a new cursor handle too, so the shape change is sent without
		// waiting for the next screen change, pointer move or wait timeout.
		CURSORINFO ci;
		ci.cbSize = sizeof(ci);
		if (GetCursorInfo(&ci) && ci.hCursor != NULL && ci.hCursor != lastcursor) {
			if (lastcursor != NULL)
				wake = true;
			lastcursor = ci.hCursor;
		}
		if (wake)
			SetEvent(dt->m_desktop->trigger_events[vncDesktop::UpdateEvent]);
		Sleep(50);
	}
	return 0;
}



void
vncDesktopThread::run()
{		
	//*******************************************************
	// INIT
	//*******************************************************
	// Save the thread's "home" desktop, under NT (no effect under 9x)
	m_desktop->m_home_desktop = GetThreadDesktop(GetCurrentThreadId());
	// Attempt to initialise and return success or failure
	m_desktop->KillScreenSaver();
	keybd_event(VK_CONTROL, 0, 0, 0);
    keybd_event(VK_CONTROL, 0, KEYEVENTF_KEYUP, 0);
	Sleep(500); //Give screen some time to kill screensaver
	m_desktop->m_selection = m_desktop->RequestedSelection();
	m_desktop->Checkmonitors();
    DWORD startup_error;
	if ((startup_error = m_desktop->Startup()) != 0) {
		desktopSelector::SelectHDESK(m_desktop->m_home_desktop);
		if (m_desktop->m_input_desktop)
			CloseDesktop(m_desktop->m_input_desktop);
		ReturnVal(startup_error);
		return;
	}
	// Succeeded to initialise ok
	ReturnVal(0);	

	initialupdate=false;	

	// All changes in the state of the display are stored in a local
	// UpdateTracker object, and are flushed to the vncServer whenever
	// client updates are about to be triggered
	rfb::SimpleUpdateTracker clipped_updates;
	rfb::ClippedUpdateTracker updates(clipped_updates, m_desktop->m_Cliprect);
	clipped_updates.enable_copyrect(true);
	rfb::Region2D rgncache;


	// Incoming update messages are collated into a single region cache
	// The region cache areas are checked for changes before an update
	// is triggered, and the changed areas are passed to the UpdateTracker
	rgncache = m_desktop->m_Cliprect;
	m_server->SetScreenOffset(m_desktop->m_ScreenOffsetx,m_desktop->m_ScreenOffsety,m_desktop->SingleDisplay());
	

	// The previous cursor position is stored, to allow us to erase the
	// old instance whenever it moves.	
	POINT tempcursorpos;
	GetCursorPos(&tempcursorpos);
	oldcursorpos = rfb::Point(tempcursorpos);
	//init vars

	int esc_counter = 0;
	while (!m_server->All_clients_initialalized())
	{
	Sleep(100);
	esc_counter++;
	if (esc_counter > 50) break;
	vnclog.Print(LL_INTERR, VNCLOG("Wait for viewer init \n"));
	}

	XRichCursorEnabled= (FALSE != m_desktop->m_server->IsXRichCursorEnabled());
	if (XRichCursorEnabled) m_server->UpdateCursorShape();

	InvalidateRect(NULL,NULL,TRUE);
	//*******************************************************
	// END INIT
	//*******************************************************
	// START PROCESSING DESKTOP MESSAGES
	/////////////////////
	/////////////////////
	// We use a dynmiac value based on cpu usage
    //DWORD MIN_UPDATE_INTERVAL=33;
	/////////////////////
	looping=true;
	SetEvent(m_desktop->restart_event);
	DWORD lastFullFrameTime = GetTimeFunction();

	rgncache.assign_union(rfb::Region2D(m_desktop->m_Cliprect));

	// We set a flag inside the desktop handler here, to indicate it's now safe
	// to handle clipboard messages
	m_desktop->SetClipboardActive(TRUE);

	m_desktop->PreventScreensaver(true);

	HANDLE ThreadHandleCheckCursorUpdates = CreateThread(NULL, 0, ThreadCheckCursorUpdates, this, 0, NULL);
	DWORD nextPass = GetTimeFunction();
	int passcounter = 0;

	while (looping && !fShutdownOrdered)
	{
		const DWORD now = GetTimeFunction();
		const DWORD wait = (int)(nextPass - now) > 0 ? nextPass - now : 0;
		const DWORD result = WaitForMultipleObjects(_countof(m_desktop->trigger_events), m_desktop->trigger_events, FALSE, wait);
		if (result == WAIT_FAILED || WaitForSingleObject(m_desktop->trigger_events[vncDesktop::QuitEvent], 0) == WAIT_OBJECT_0)
			break;
		if (result == WAIT_OBJECT_0 + vncDesktop::UpdateEvent)
			ResetEvent(m_desktop->trigger_events[vncDesktop::UpdateEvent]);
		if (WaitForSingleObject(m_desktop->trigger_events[vncDesktop::FullUpdateEvent], 0) == WAIT_OBJECT_0) {
			ResetEvent(m_desktop->trigger_events[vncDesktop::FullUpdateEvent]);
			rgncache.assign_union(m_desktop->m_Cliprect);
			m_exact_check_pending = true;
		}
		if ((int)(nextPass - GetTimeFunction()) > 0)
			continue;

		// The sink window restarts with the desktop. If it is not up in 10 seconds,
		// something went wrong.
		if (WaitForSingleObject(m_desktop->restart_event, 10000) != WAIT_OBJECT_0)
			break;

		// MaxCpu() == 100  PowerMode
		if (settings->getMaxCpu() != 100) {
			if (passcounter == 0 || passcounter == 5 || passcounter == 10) {
				cpuUsage = usage.GetUsage();
				int cpu_diff = (int)cpuUsage - (int)settings->getMaxCpu();
				if (cpu_diff > 0) {
					// Over target: step up proportionally (faster reaction, min 5ms)
					MIN_UPDATE_INTERVAL += (DWORD)std::max(5, cpu_diff / 2);
				} else {
					// Under target: step down slowly to avoid oscillation (min 5ms)
					DWORD step = (DWORD)std::max(5, (-cpu_diff) / 4);
					MIN_UPDATE_INTERVAL = (MIN_UPDATE_INTERVAL > step + MIN_UPDATE_INTERVAL_MIN)
						? MIN_UPDATE_INTERVAL - step : MIN_UPDATE_INTERVAL_MIN;
				}
				if (MIN_UPDATE_INTERVAL<MIN_UPDATE_INTERVAL_MIN)
					MIN_UPDATE_INTERVAL=MIN_UPDATE_INTERVAL_MIN;
				if (MIN_UPDATE_INTERVAL>MIN_UPDATE_INTERVAL_MAX)
					MIN_UPDATE_INTERVAL=MIN_UPDATE_INTERVAL_MAX;
			}
		}
		else
			MIN_UPDATE_INTERVAL = 25;
		passcounter = (passcounter + 1) % 20;
		nextPass = GetTimeFunction() + std::max<DWORD>(MIN_UPDATE_INTERVAL, 1000 / settings->getMaxFPS());

		if (!handle_display_change(rgncache, clipped_updates, updates))
			break;
		update_app_lockout();

		m_desktop->m_UltraEncoder_used = m_desktop->m_server->IsThereAUltraEncodingClient();
		m_desktop->m_Ultra2Encoder_used = m_desktop->m_server->IsThereAUltra2EncodingClient();

		// Recovery and the retry from GDI run also while nobody wants updates.
		if (!PreConnect && !m_appLockout && m_desktop->MaintainSource()) {
			rgncache.assign_union(m_desktop->m_Cliprect);
			m_exact_check_pending = true;
		}

		bool updatewanted;
		{
			std::lock_guard l(m_desktop->m_update_lock);
			updatewanted = m_desktop->m_server->UpdateWanted() || !initialupdate;
		}
		// A seeding or recovering source must reach its deadlines also while nobody wants updates.
		const bool seeding = !PreConnect && (!m_desktop->m_source || !m_desktop->m_source->ready());
		if (!updatewanted && !m_exact_check_pending && !seeding)
			continue;

		CaptureSource* source = (PreConnect || m_appLockout) ? NULL : m_desktop->m_source.get();
		CaptureSource::PrepareResult prepared = { CaptureSource::Prepared::Nothing, S_OK };
		if (source) {
			prepared = source->prepare();
			if (prepared.kind == CaptureSource::Prepared::Failed) {
				source->finish();
				m_desktop->CaptureFailed(prepared.error);
				rgncache.assign_union(m_desktop->m_Cliprect);
				m_exact_check_pending = true;
				// Null while a lost duplication waits for the next pass.
				source = m_desktop->m_source.get();
				prepared = source ? source->prepare() : CaptureSource::PrepareResult{ CaptureSource::Prepared::Nothing, S_OK };
			}
		}

		{
			std::lock_guard l(m_desktop->m_update_lock);
			const vncDesktop::CursorSnapshot cursor = m_desktop->TakeCursorSnapshot();
			const bool cursormoved = cursor.pos.x != oldcursorpos.x || cursor.pos.y != oldcursorpos.y;
			if (cursormoved) {
				oldcursorpos = rfb::Point(cursor.pos);
				m_desktop->idle_counter = 0;
				m_desktop->m_server->UpdateMouse();
			}
			XRichCursorEnabled = (FALSE != m_desktop->m_server->IsXRichCursorEnabled());
			// The viewers show the cursor at the previous footprint until that area is checked.
			const rfb::Rect cursorArea = (source && !XRichCursorEnabled) ? cursor.footprint : rfb::Rect();
			rgncache.assign_union(m_desktop->m_cursorFootprint);
			rgncache.assign_union(cursorArea);

			if (prepared.kind == CaptureSource::Prepared::Frames)
				source->commit(rgncache);
			if (source && source->takeExactCheck())
				m_exact_check_pending = true;
			// Moved windows become CopyRect only on a captured frame.
			const bool liveFrame = source && source->ready();
			const bool copyRects = liveFrame && source->usesCopyRects();
			bool s_moved = copyRects && m_desktop->CalcCopyRects(updates);
			if (m_appLockout) {
				m_desktop->m_buffer.WriteMessageOnScreen("UltraVVNC running as application doesn't \nhave permission to acces \nUAC protected windows.\n\nScreen is locked until the remote user \nunlock this window");
				rgncache.assign_union(rfb::Rect(0, 0, 300, 120));
			}

			// CHECK FOR COPYRECTS
			// This actually just checks where the Foreground window is
			// Back added, no need to stop polling during move
			if (copyRects && (cpuUsage < settings->getMaxCpu()/2) && !s_moved)
				s_moved=m_desktop->CalcCopyRects(updates);

			// A copy reads the back buffer, which still holds the previous cursor, and its
			// destination is left out of the check: check the area instead when a copy comes
			// within a scale cell of either cursor footprint.
			const rfb::Region2D cursorRegion = rfb::Region2D(m_desktop->m_cursorFootprint).union_(rfb::Region2D(cursorArea));
			if (!cursorRegion.is_empty() && !clipped_updates.get_copied_region().is_empty()) {
				rfb::UpdateInfo copies;
				clipped_updates.get_update(copies);
				const int margin = m_desktop->m_buffer.GetScale();
				bool nearCursor = false;
				for (const rfb::Rect& dest : copies.copied) {
					const rfb::Rect grown(dest.tl.x - margin, dest.tl.y - margin, dest.br.x + margin, dest.br.y + margin);
					if (!cursorRegion.intersect(rfb::Region2D(grown)).is_empty() ||
						!cursorRegion.intersect(rfb::Region2D(grown.translate(copies.copy_delta.negate()))).is_empty())
						nearCursor = true;
				}
				if (nearCursor) {
					rgncache.assign_union(clipped_updates.get_copied_region());
					clipped_updates.clear();
				}
			}

			// The cursor is in the DIB only from here until the check has copied it to the
			// back buffer, so the DIB holds a clean desktop between passes.
			const rfb::Rect drawnCursor = liveFrame ? cursorArea : rfb::Rect();
			if (!drawnCursor.is_empty())
				m_desktop->DrawSoftwareCursor(cursor);

			// Scale the area into the viewer buffer. The source already wrote the pixels.
			bool validFrame;
			if (PreConnect) {
				// The picker is drawn again each pass, maybe with a new session list.
				m_desktop->m_buffer.WriteMessageOnScreenPreConnect();
				rgncache.assign_union(m_desktop->m_Cliprect);
				validFrame = true;
			}
			else {
				m_desktop->m_buffer.GrabRegion(rgncache);
				validFrame = m_appLockout || liveFrame;
			}

			if (XRichCursorEnabled && (m_desktop->m_hcursor != m_desktop->m_hOldcursor || m_desktop->m_buffer.IsShapeCleared())) {
				m_desktop->m_hOldcursor = m_desktop->m_hcursor;
				m_desktop->m_buffer.SetCursorPending(TRUE);
				m_desktop->m_server->UpdateMouse();
				m_server->UpdateCursorShape();
			}

			// SCAN THE CHANGED REGION FOR ACTUAL CHANGES
			// Polling returns hints as to areas that may have changed.
			// We check the suggested areas, and just send the ones that
			// have actually changed.
			// Note that we deliberately don't check the copyrect destination
			// here, to reduce the overhead & the likelihood of corrupting the
			// backbuffer contents.
			rfb::Region2D checkrgn;
			rfb::Region2D changedrgn;
			rfb::Region2D cachedrgn;

			//Update the backbuffer for the copyrect region
			if (!clipped_updates.get_copied_region().is_empty()) {
				rfb::UpdateInfo update_info;
				rfb::RectVector::const_iterator i;
				clipped_updates.get_update(update_info);
				if (!update_info.copied.empty()) 
					for (i=update_info.copied.begin(); i!=update_info.copied.end(); i++) 						
						m_desktop->m_buffer.CopyRect(*i, update_info.copy_delta);
			}
			//Remove the copyrect region from the other updates																
			checkrgn = rgncache.subtract(clipped_updates.get_copied_region());	
			//make sure the copyrect is checked next update
			if (!validFrame) {
				// Keep the region for the first complete frame.
			}
			else if (!clipped_updates.get_copied_region().is_empty() && (cpuUsage < settings->getMaxCpu()/2)) {

				rfb::UpdateInfo update_info;
				rfb::RectVector::const_iterator i;
				clipped_updates.get_update(update_info);
				if (!update_info.copied.empty())  {
					for (i=update_info.copied.begin(); i!=update_info.copied.end(); i++) {
						rfb::Rect rect;
						rect.br.x=i->br.x+4;
						rect.br.y=i->br.y+4;
						rect.tl.x=i->tl.x-4;
						rect.tl.y=i->tl.y-4;
						rgncache=rgncache.union_(rect);
						rfb::Rect src = rect.translate(update_info.copy_delta.negate());
						src = src.intersect(m_desktop->m_Cliprect);
						rgncache=rgncache.union_(src);
					}
				}
			}
			else
				rgncache = clipped_updates.get_copied_region();


			//Check all regions for changed and cached parts
			//This is very cpu intensive, only check once for all viewers
			//checkrgn = checkrgn.intersect(m_desktop->m_Cliprect);

			// A cursor drawn or erased, or the picker's text, can differ from the back buffer
			// only in thin lines, which the sampled check can miss: compare those in full.
			rfb::Region2D exactArea = rfb::Region2D(m_desktop->m_cursorFootprint).union_(rfb::Region2D(drawnCursor));
			if (PreConnect)
				exactArea.assign_union(m_desktop->m_Cliprect);
			const rfb::Region2D cursorCheck = validFrame ? checkrgn.intersect(exactArea) : rfb::Region2D();
			checkrgn = checkrgn.subtract(cursorCheck);
			if (validFrame && !cursorCheck.is_empty()) {
				const int accuracy = m_desktop->m_buffer.GetAccuracy();
				m_desktop->m_buffer.SetAccuracy(1);
				m_desktop->m_buffer.CheckRegion(changedrgn, cachedrgn, cursorCheck, false);
				m_desktop->m_buffer.SetAccuracy(accuracy);
			}
			if (validFrame && (!checkrgn.is_empty() || !cursorCheck.is_empty())) {
				bool fullframe = false;
				if (m_desktop->m_Ultra2Encoder_used && updatewanted) {
					// Time-based full-frame: every 2s regardless of frame rate.
					// Previously frame-count-based (every 10 frames) which
					// caused CPU spikes at high fps and missed refreshes when throttled.
					DWORD nowFF = GetTimeFunction();
					if (nowFF - lastFullFrameTime >= 2000) {
						lastFullFrameTime = nowFF;
						checkrgn.assign_union(m_desktop->m_Cliprect);
						fullframe = true;
					}
				}

				// Force a full initial update so the viewer receives the entire
				// current frame, avoiding the multi-monitor "initial black screen"
				// where the first incremental update is empty.
				if (!initialupdate) {
					checkrgn.assign_union(m_desktop->m_Cliprect);
					fullframe = true;
				}

				if (m_exact_check_pending) {
					const int accuracy = m_desktop->m_buffer.GetAccuracy();
					m_desktop->m_buffer.SetAccuracy(1);
					m_desktop->m_buffer.CheckRegion(changedrgn,cachedrgn, checkrgn, fullframe);
					m_desktop->m_buffer.SetAccuracy(accuracy);
					// The CopyRect area was left out of this check and is checked next pass
					if (clipped_updates.get_copied_region().is_empty())
						m_exact_check_pending = false;
				}
				else
					m_desktop->m_buffer.CheckRegion(changedrgn,cachedrgn, checkrgn, fullframe);

				m_server->initialCapture_done();
				if (!initialupdate) {
					m_server->InitialUpdate(true);
					initialupdate=true;
				}
			}
			m_desktop->RestoreSoftwareCursor();
			// Without a check the viewers still show the previous footprint.
			if (validFrame)
				m_desktop->m_cursorFootprint = drawnCursor;
			updates.add_changed(changedrgn);
			updates.add_cached(cachedrgn);

			clipped_updates.get_update(m_server->GetUpdateTracker());
		}

		if (source)
			source->finish();

		// Clear the update tracker and region cache an solid
		clipped_updates.clear();
		// screen blanking
		if (m_desktop->m_screen_in_powersave && (!VNC_OSVersion::getInstance()->CaptureAlphaBlending() || m_desktop->CapturesWithDxgi())) {
			DWORD new_timer=GetTickCount();
			if ((new_timer-monitor_sleep_timer)>500) {
				SendMessage(m_desktop->m_hwnd,WM_SYSCOMMAND,SC_MONITORPOWER,(LPARAM)2);
				monitor_sleep_timer=new_timer;
			}
		}

	}//while
	looping = false;
	const bool blockOwned = m_desktop->CloseBlockAcquisition();
	m_server->KillAuthClients();

	if (ThreadHandleCheckCursorUpdates)
	{
		WaitForSingleObject( ThreadHandleCheckCursorUpdates, 5000 );
		CloseHandle(ThreadHandleCheckCursorUpdates);
		ThreadHandleCheckCursorUpdates = NULL;
	}
	
	m_desktop->SetClipboardActive(FALSE);
	
	// A client that holds the block releases it in its own cleanup.
	if (!blockOwned)
		m_desktop->SetBlockInputState(false);
	m_desktop->PreventScreensaver(false);
	
	// Clear the shift modifier keys, now that there are no remote clients
	vncKeymap::ClearShiftKeys();
	
	// Switch back into our home desktop, under NT (no effect under 9x)
	//TAG14
	LayeredWindows::CloseBlackWindow();
	g_DesktopThread_running=false;
	m_desktop->Shutdown();
}

void writeLog(char *sender, char *text)
{
#ifdef _DEBUG
	char mess[3000];
	SYSTEMTIME st;
	GetSystemTime(&st);       // get current time
	int len = sprintf_s(mess, "%04d-%02d-%02d %02d:%02d:%02d.%03d %40s %s\r\n", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, sender, text);

	OutputDebugString(mess);
#endif
}

void WriteLog(char* sender, char *format, ...)
{
	char temp[1000];
	va_list args;
	va_start(args, format);
	vsprintf_s(temp, format, args);
	va_end(args);
	writeLog(sender, temp);
}
