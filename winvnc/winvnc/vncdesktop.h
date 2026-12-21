// This file is part of UltraVNC
// https://github.com/ultravnc/UltraVNC
// https://uvnc.com/
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// SPDX-FileCopyrightText: Copyright (C) 2002-2025 UltraVNC Team Members. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999-2002 Vdacc-VNC & eSVNC Projects. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 2000-2002 Const Kaplinsky. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 2002 RealVNC Ltd. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999 AT&T Laboratories Cambridge. All Rights Reserved.
//


// vncDesktop object

// The vncDesktop object handles retrieval of data from the
// display buffer. It also uses the RFBLib DLL to supply
// information on mouse movements and screen updates to
// the server

class vncDesktop;
class vncDesktopThread;

#if !defined(_WINVNC_VNCDESKTOP)
#define _WINVNC_VNCDESKTOP
#pragma once

// Include files
#include "stdhdrs.h"

class vncServer;
#include "rfbRegion.h"
#include "rfbUpdateTracker.h"
#include "vncbuffer.h"
#include "translate.h"
#include <list>
#include <set>
#include "common/Clipboard.h"
#include <atomic>
#include <mutex>
#include <string>
#include <memory>
#include <vector>
#include "CaptureSource.h"

#define MULTI_MON_PRIMARY		0
#define MULTI_MON_ALL			99

typedef std::vector<COLORREF> RGBPixelList;   // List of RGB values (pixels)
typedef std::vector<RGBPixelList*> GridsList; // List of Grids of pixels
typedef std::set<HWND> WindowsList;       // List of windows handles


// Constants
extern const char szDesktopSink[];

// initialization errors
#define ERROR_DESKTOP_NO_PALETTE 					    1
#define ERROR_DESKTOP_INIT_FAILED 					    2
#define ERROR_DESKTOP_UNSUPPORTED_PIXEL_ORGANIZATION    3
#define ERROR_DESKTOP_UNSUPPORTED_PIXEL_FORMAT 		    4
#define ERROR_DESKTOP_NO_HOOKWINDOW 				    5
#define ERROR_DESKTOP_NO_ROOTDC                         6
#define ERROR_DESKTOP_NO_BITBLT                         7
#define ERROR_DESKTOP_NO_GETDIBITS                      8
#define ERROR_DESKTOP_NO_COMPATBITMAP                   9
#define ERROR_DESKTOP_NO_DISPLAYFORMAT                  10
#define ERROR_DESKTOP_OUT_OF_MEMORY                     11
#define ERROR_DESKTOP_NO_DIBSECTION_OR_COMPATBITMAP     12
#define ERROR_DESKTOP_NO_DESKTOPTHREAD                  13

class LayeredWindows;
class DxgiSource;

// Class definition
// multi monitor
struct monitor
{
	int Width;
	int Height;
	int Depth;
	int offsetx;
	int offsety;
	char DeviceName[32];
};

// The area a viewer asked for: all monitors, or one monitor by device name.
// An empty or unknown device name means the primary monitor.
struct MonitorSelection
{
	bool all = false;
	std::string device;
	bool operator==(const MonitorSelection& other) const { return all == other.all && (all || device == other.device); }
	bool operator!=(const MonitorSelection& other) const { return !(*this == other); }
};

typedef struct _sessionmessage
{
	DWORD ID;
	char type[32];
	char name[32];
	char username[32];
}sessionmsg;


class vncDesktop
{
// Methods
public:
	// Make the desktop thread & window proc friends
	friend class vncDesktopThread;
	friend class vncServer;
	friend class vncClientThread;
	friend class GdiSource;
	friend class DxgiSource;
	friend LRESULT CALLBACK DesktopWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

	// Create/Destroy methods
	vncDesktop();
	~vncDesktop();

	monitor mymonitor[100];

	DWORD Init(vncServer *pSrv);

	// Tell the desktop hooks to grab & update a particular rectangle
	void UpdateFullScreen();
	
	// Kick the desktop hooks to perform an update
	void TriggerUpdate();

	// Get a reference to the desktop update lock
	// The lock is held while data is being grabbed and copied
	// to the back buffer, and while changes are being passed to
	// clients
	std::recursive_mutex &GetUpdateLock() {return m_update_lock;};

	// Screen translation, capture, info
	void FillDisplayInfo(rfbServerInitMsg *scrInfo);
	void CaptureScreen(const rfb::Rect &UpdateArea, BYTE *scrBuff, UINT scrBuffSize);
	int ScreenBuffSize();
	HWND Window() {return m_hwnd;};

	// Mouse related
	struct CursorSnapshot {
		POINT pos;			// desktop coordinates
		HCURSOR handle;		// null when the cursor is hidden
		POINT drawAt;		// buffer coordinates of the bitmap's top left
		rfb::Rect footprint;	// drawn pixels, clipped to the buffer
	};
	CursorSnapshot TakeCursorSnapshot();
	// Saves the clean pixels under the footprint, then draws the cursor into the DIB.
	void DrawSoftwareCursor(const CursorSnapshot& cursor);
	void RestoreSoftwareCursor();
	// The footprint drawn in the previous pass: the viewers still show the cursor there.
	rfb::Rect m_cursorFootprint;
	rfb::Rect MouseRect();
	// CURSOR HANDLING
	BOOL GetRichCursorData(BYTE *databuf, HCURSOR hcursor, int width, int height, BOOL isColorCursor);
	HCURSOR GetCursor() { return m_hcursor; }

	// Clipboard manipulation
	void SetClipText(LPSTR text);
	// adzm - 2010-07 - Extended clipboard
	bool SetClipTextEx(ExtendedClipboardDataMessage& extendedClipboardDataMessage, ClipboardData& data);

	// Method to obtain the DIBsection buffer if fast blits are enabled
	// If they're disabled, it'll return NULL
	inline VOID *OptimisedBlitBuffer() {return m_DIBbits;};

	// adzm - 2010-07 - Extended clipboard
	//BOOL	m_initialClipBoardSeen;

	// Handler for pixel data grabbing and region change checking
	vncBuffer		m_buffer;
		//SINGLE WINDOW
	vncServer		*GetServerPointer() {return m_server;};
	rfb::Rect		GetSize();
	void		SetCaptureArea(int x, int y, int width, int height);

	int m_ScreenOffsetx;
	int m_ScreenOffsety;
	//
	DWORD color[10];
	// added jeff
	LayeredWindows *layeredWindows;
	void SetSW(int x,int y);
	void SetMonitor(int nbr);
	void SelectAllMonitors(bool all);
	MonitorSelection RequestedSelection();
	bool m_UltraEncoder_used;
	bool m_Ultra2Encoder_used;
	rfb::Rect		m_Cliprect;//the region to check

	void Checkmonitors();
    // 28 Mar 2008 jdp
    void SetBlockInputState(bool newstate);
	bool TryAcquireBlock();
	void ReleaseBlock();
	bool CloseBlockAcquisition();
	void PreventScreensaver(bool state);
	bool GetBlockInputState() const { return m_bIsInputDisabledByClient; }
	bool InputBlockRequested() const;
	void RefreshLocalInputBlock();
	void UpdateNativeInputBlock(bool requestedByClient);
	BOOL InitWindow();
	enum CaptureEvent {
		UpdateEvent,
		FullUpdateEvent,
		QuitEvent,
		CaptureEventCount
	};
	HANDLE trigger_events[CaptureEventCount];
	HANDLE restart_event;
	DWORD pumpID;

	// The current mouse position
	rfb::Rect		m_cursorpos;
	void WriteMessageOnScreen(char*,BYTE *scrBuff, UINT scrBuffSize);
	void WriteMessageOnScreenPreConnect( BYTE *scrBuff, UINT scrBuffSize);

	sessionmsg *sesmsg ;
	int aantal_session;
	vncServer 		*m_server;
	// Screen info
	rfbServerInitMsg	m_scrinfo;
	void requestMouseShapeUpdate();
	int nr_monitors;
protected:

	// Routines to hook and unhook us
	DWORD Startup();
	DWORD PreConnectStartup();
	BOOL Shutdown();
	
	// Init routines called by the child thread
	BOOL InitDesktop();
	void KillScreenSaver();
//	void KillWallpaper();
//	void RestoreWallpaper();
	DWORD InitBitmap();
	DWORD PreConnectInitBitmap();
	BOOL ThunkBitmapInfo();
	DWORD SetPixFormat();
	BOOL SetPixShifts();
	BOOL SetPalette();
	int m_timer;

	// Fetching pixel data to a buffer, and handling copyrects
	void CopyToBuffer(const rfb::Rect &rect, BYTE *scrBuff, UINT scrBuffSize);
	bool CalcCopyRects(rfb::UpdateTracker &tracker);

	// Routine to attempt enabling optimised DIBsection blits
	DWORD EnableOptimisedBlits();

	// Convert a bit mask eg. 00111000 to max=7, shift=3
	static void MaskToMaxAndShift(DWORD mask, CARD16 &max, CARD8 &shift);
	
	// Enabling & disabling clipboard handling
	void SetClipboardActive(BOOL active) {m_clipboard_active = active;};

	// Modif sf@2002 - v1.1.0 - FastDetectChanges stuff
	bool FastDetectChanges(rfb::Region2D &rgn, rfb::Rect &rect, int nZone, bool fTurbo);
	GridsList    m_lGridsList;   // List of changes detection grids
	WindowsList  m_lWList;		 // List of Windows handles  
	// HDC	         m_hDC;			 // Local Screen Device context to capture our Grid of pixels 
	int          m_nGridCycle;   // Cycle index for grid shifting

	// sf@2002 - Text Chat - No more used for now

	// DATA

	// Generally useful stuff	
	vncDesktopThread	*m_thread;
	std::atomic<HWND> m_hwnd{nullptr};
	//UINT			m_timerid;
	HWND			m_hnextviewer;
	// adzm - 2010-07 - Fix clipboard hangs
	bool			m_settingClipboardViewer;
	BOOL			m_clipboard_active;

	// device contexts for memory and the screen
	HDC				m_hmemdc;
	HDC				m_hrootdc_Desktop;

	// New and old bitmaps
	HBITMAP			m_membitmap;
	// Recursive: the update thread re-locks it around its sends, and the desktop
	// thread holds it when a format change reaches DisableProtocol.
	std::recursive_mutex	m_update_lock;

	rfb::Rect		m_bmrect;
	struct _BMInfo {
		BOOL			truecolour;
		BITMAPINFO		bmi;
		// Colormap info - comes straight after BITMAPINFO - **HACK**
		RGBQUAD			cmap[256];
	} m_bminfo;	

	// These are the red, green & blue masks for a pixel
	DWORD			m_rMask, m_gMask, m_bMask;

	// This is always handy to have
	int				m_bytesPerRow;

	// Handle of the default cursor
	HCURSOR			m_hcursor;
	HCURSOR			m_hOldcursor; // sf@2002

	// Handle of the basic arrow cursor
	HCURSOR			m_hdefcursor;

	// Boolean flag to indicate when the display resolution has changed
	std::atomic<bool>	m_displaychanged{false};
	// From the physical topology: a monitor that cannot be enumerated still counts.
	bool SingleDisplay() const { return GetSystemMetrics(SM_CMONITORS) == 1; }
	BOOL			m_screensize_changed;

	// Extra vars used for the DIBsection optimisation
	VOID			*m_DIBbits;
	BOOL			m_formatmunged;

	// Info used for polling modes
	UINT			m_pollingcycle;
	// rfb::Rect		m_fullscreen; // sf@2002 - v1.1.0

	// Handling of the foreground window, to produce CopyRects
	HWND			m_foreground_window;
	rfb::Rect		m_foreground_window_rect;

	//SINGLE WINDOW
	int m_SWOffsetx;
	int m_SWOffsety;

	bool m_screen_in_powersave;
	bool m_Black_window_active;
	DWORD m_captureROP;			// Cached BitBlt ROP: SRCCOPY or (CAPTUREBLT|SRCCOPY)
	void UpdateCaptureROP();	// Recompute m_captureROP; call after settings/aero/blank change

	//	[v1.0.2-jp1 fix] Monitor Blanking
	//BOOL m_grayed;
	//WORD bk_gamma[3][256];
	
	void PostInputFilterUpdate();
	void ApplyInputFilterState();
	void SetInputFilters(bool enabled);
	HHOOK m_keyboardFilter = nullptr;
	HHOOK m_mouseFilter = nullptr;
	std::mutex m_nativeInputBlockLock;
	DWORD m_nativeInputBlockOwner = 0;
	std::atomic<bool> m_nativeInputBlockActive{false};
	// Guards only the block owner token: the blank side effects run outside it.
	std::mutex m_blockOwnerLock;
	bool m_blockOwned = false;
	bool m_blockAcquisitionClosed = false;

	HANDLE InitWindowThreadh;
	void StopInitWindowthread();
	bool StartInitWindowthread();
	void ShutdownInitWindowthread();
	std::atomic<bool> m_onDefaultDesktop{false};
	// The sink window runs on the Default desktop. Unlike m_onDefaultDesktop it
	// stays set while a capture restart keeps the sink, so the input filters stay.
	std::atomic<bool> m_sinkOnDefaultDesktop{false};
	int nr_rects;
	HWND hDeskWnd;
	HWND hFolderView;
	rfb::Region2D iconregion;
	bool blankmonitorstate;

	rfb::Rect m_cursorSaved;
	std::vector<BYTE> m_cursorPixels;
	// Null in PreConnect mode (synthetic image), after Shutdown, and while a lost
	// DXGI duplication waits for MaintainSource to duplicate again.
	std::unique_ptr<CaptureSource> m_source;
	// A DXGI source seeding beside the live GDI source, after a retry.
	std::unique_ptr<DxgiSource> m_candidate;
	HRESULT StartSource(std::unique_ptr<CaptureSource> source);
	rfb::Rect CaptureArea() const;
	bool CapturesWithDxgi() const;
	// Desktop thread, before a pass prepares. True when the source changed: the
	// caller queues a full exact check, because the new pixels differ at least in alpha.
	bool MaintainSource();
	// The source's prepare failed; the caller queues a full exact check.
	void CaptureFailed(HRESULT reason);
	void DxgiFailed(HRESULT reason, bool lost);
	void ScheduleDxgiRetry();
	// DXGI recovery: a lost duplication is duplicated again on the next pass, until
	// MaxDxgiFailures failures in a row; then GDI retries DXGI after a growing delay.
	bool m_dxgiLost = false;
	int m_dxgiFailures = 0;
	ULONGLONG m_nextDxgiTry = 0;
	DWORD m_dxgiRetryMs = 1000;

	// Guards the request, and mymonitor against viewer threads. Only the desktop
	// thread writes mymonitor, so it reads it without the lock.
	std::mutex m_selectionLock;
	MonitorSelection m_requestedSelection;
	// The selection of the captured area. Desktop thread only.
	MonitorSelection m_selection;
	int FindMonitor(const MonitorSelection& selection) const;
	MonitorSelection SelectionOf(int index) const;

	std::atomic<bool> m_bIsInputDisabledByClient{false};

private:
	HDESK m_input_desktop;
	HDESK m_home_desktop;
	bool BlitScreen(const rfb::Rect& rect, int offsetX, int offsetY);
	int idle_counter;
	bool change_found;
	//POINT	old_caret_pt;
};

#endif // _WINVNC_VNCDESKTOP
