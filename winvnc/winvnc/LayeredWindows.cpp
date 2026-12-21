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
#include <time.h>
#include "resource.h"
#include "vncdesktop.h"
#include "vncdesktopthread.h"
#include "vncOSVersion.h"
#include "LayeredWindows.h"
#include "SettingsManager.h"
#include <wincodec.h>
#include <algorithm>
#include <mutex>


HWND LayeredWindows::hwnd;
HINSTANCE LayeredWindows::hInst;
int LayeredWindows::wd;
int LayeredWindows::ht;
RECT LayeredWindows::rect;
HFONT LayeredWindows::hFont;
HPEN LayeredWindows::hPen;
char LayeredWindows::infoMsg[255] = { 0 };
bool LayeredWindows::set_OSD = false;

LayeredWindows::LayeredWindows()
{
   hwnd = NULL;
   hInst = NULL;
   HDC hDC = GetDC(NULL);
   nHeight = MulDiv(-18, GetDeviceCaps(hDC, LOGPIXELSY), 72);
   ReleaseDC(NULL, hDC);
   hPen = CreatePen(PS_DASHDOTDOT, 5, RGB(255, 0, 0));
   hFont = CreateFont(nHeight, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, ANSI_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, NONANTIALIASED_QUALITY, DEFAULT_PITCH, "Verdana");   
}
LayeredWindows::~LayeredWindows()
{
    DeleteObject(hFont);
    DeleteObject(hPen);
}

HBITMAP LayeredWindows::DoGetBkGndBitmap2(IN CONST UINT uBmpResId)
{
    static HBITMAP hbmBkGnd = NULL;
    if (NULL == hbmBkGnd)
    {
        char WORKDIR[MAX_PATH];
        char mycommand[MAX_PATH];
        if (GetModuleFileName(NULL, WORKDIR, MAX_PATH)) {
            char* p = strrchr(WORKDIR, '\\');
            if (p == NULL) return 0;
            *p = '\0';
        }
        strcpy_s(mycommand, WORKDIR);
        strcat_s(mycommand, "\\background.bmp");

        hbmBkGnd = (HBITMAP)LoadImage(NULL, mycommand, IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE);
        if (hbmBkGnd == NULL) {
            hbmBkGnd = (HBITMAP)LoadImage(
                GetModuleHandle(NULL), MAKEINTRESOURCE(IDB_LOGO64), IMAGE_BITMAP, 0, 0, LR_CREATEDIBSECTION);
        }
        BITMAPINFOHEADER h2;
        h2.biSize = sizeof(h2);
        h2.biBitCount = 0;
        HDC hxdc = CreateDC("DISPLAY", NULL, NULL, NULL);
        GetDIBits(hxdc, hbmBkGnd, 0, 0, NULL, (BITMAPINFO*)&h2, DIB_RGB_COLORS);
        wd = h2.biWidth; ht = h2.biHeight;
        DeleteDC(hxdc);
        if (NULL == hbmBkGnd)
            hbmBkGnd = (HBITMAP)-1;
    }
    return (hbmBkGnd == (HBITMAP)-1)
        ? NULL : hbmBkGnd;
}


BOOL LayeredWindows::DoSDKEraseBkGnd2(IN CONST HDC hDC, IN CONST COLORREF crBkGndFill)
{
    HBITMAP hbmBkGnd = DoGetBkGndBitmap2(0);
    if (hDC && hbmBkGnd)
    {
        RECT rc;
        if ((ERROR != GetClipBox(hDC, &rc)) && !IsRectEmpty(&rc)) {
            HDC hdcMem = CreateCompatibleDC(hDC);
            if (hdcMem) {
                HBRUSH hbrBkGnd = CreateSolidBrush(crBkGndFill);
                if (hbrBkGnd) {
                    HGDIOBJ hbrOld = SelectObject(hDC, hbrBkGnd);
                    if (hbrOld) {
                        SIZE size = { (rc.right - rc.left), (rc.bottom - rc.top) };
                        if (PatBlt(hDC, rc.left, rc.top, size.cx, size.cy, PATCOPY)) {
                            HGDIOBJ hbmOld = SelectObject(hdcMem, hbmBkGnd);
                            if (hbmOld) {
                                StretchBlt(hDC, 0, 0, size.cx, size.cy, hdcMem, 0, 0, wd, ht, SRCCOPY);
                                SelectObject(hdcMem, hbmOld);
                            }
                        }
                        SelectObject(hDC, hbrOld);
                    }
                    DeleteObject(hbrBkGnd);
                }
                DeleteDC(hdcMem);
            }
        }
    }
    return TRUE;
}

namespace {

struct BlankLayout {
    bool enabled;
    char logo[MAX_PATH * 4];
    wchar_t text[kBlankTextCapacity];
    COLORREF background;
    COLORREF textColor;
    wchar_t font[LF_FACESIZE];
    int fontSize;
    bool useLogo;
};

thread_local BlankLayout blankLayout;

// A start that "off" has cancelled must not show its window, and "off" closes the window
// that is shown, not one found by class name that may still be closing.
std::mutex blackWindowLock;
HWND blackWindow = NULL;
unsigned int blackWindowStart = 0;

INIT_ONCE blankLogoOnce = INIT_ONCE_STATIC_INIT;
HBITMAP blankLogo = NULL;
char blankLogoPath[MAX_PATH * 4];
int blankLogoWidth = 0;
int blankLogoHeight = 0;

HRESULT DecodeLogoFile(const char* path)
{
    wchar_t widePath[MAX_PATH * 4];
    if (MultiByteToWideChar(CP_ACP, 0, path, -1, widePath, ARRAYSIZE(widePath)) == 0)
        return HRESULT_FROM_WIN32(GetLastError());

    IWICImagingFactory* factory = NULL;
    IWICBitmapDecoder* decoder = NULL;
    IWICBitmapFrameDecode* frame = NULL;
    IWICFormatConverter* converter = NULL;
    HBITMAP bitmap = NULL;
    void* bits = NULL;
    UINT width = 0;
    UINT height = 0;

    // Named v1 explicitly: with _WIN32_WINNT 0x0602 the Windows SDK maps CLSID_WICImagingFactory to v2, mingw to v1.
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory1, NULL, CLSCTX_INPROC_SERVER,
        IID_IWICImagingFactory, reinterpret_cast<void**>(&factory));
    if (SUCCEEDED(hr))
        hr = factory->CreateDecoderFromFilename(widePath, NULL, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder);
    if (SUCCEEDED(hr))
        hr = decoder->GetFrame(0, &frame);
    if (SUCCEEDED(hr))
        hr = factory->CreateFormatConverter(&converter);
    if (SUCCEEDED(hr))
        hr = converter->Initialize(frame, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, NULL, 0.0, WICBitmapPaletteTypeCustom);
    if (SUCCEEDED(hr))
        hr = converter->GetSize(&width, &height);
    if (SUCCEEDED(hr) && (width == 0 || height == 0))
        hr = E_INVALIDARG;
    if (SUCCEEDED(hr) && (width > INT_MAX || height > INT_MAX || width > UINT_MAX / 4 || height > UINT_MAX / (width * 4)))
        hr = HRESULT_FROM_WIN32(ERROR_ARITHMETIC_OVERFLOW);
    if (SUCCEEDED(hr)) {
        BITMAPINFO bmi = {};
        bmi.bmiHeader.biSize = sizeof(bmi.bmiHeader);
        bmi.bmiHeader.biWidth = static_cast<LONG>(width);
        bmi.bmiHeader.biHeight = -static_cast<LONG>(height);
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        bitmap = CreateDIBSection(NULL, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
        if (bitmap == NULL)
            hr = E_OUTOFMEMORY;
    }
    if (SUCCEEDED(hr))
        hr = converter->CopyPixels(NULL, width * 4, width * 4 * height, static_cast<BYTE*>(bits));

    if (converter) converter->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    if (factory) factory->Release();

    if (FAILED(hr)) {
        if (bitmap) DeleteObject(bitmap);
        return hr;
    }
    blankLogo = bitmap;
    blankLogoWidth = static_cast<int>(width);
    blankLogoHeight = static_cast<int>(height);
    return S_OK;
}

BOOL CALLBACK DecodeBlankLogo(PINIT_ONCE, PVOID path, PVOID*)
{
    strcpy_s(blankLogoPath, static_cast<const char*>(path));
    HRESULT hr = DecodeLogoFile(static_cast<const char*>(path));
    if (FAILED(hr))
        vnclog.Print(LL_INTERR, VNCLOG("cannot load blank screen logo %s (0x%08lx)\n"), static_cast<const char*>(path), static_cast<unsigned long>(hr));
    return TRUE;
}

void LoadBlankLayout()
{
    // A settings reload can race with this copy, so the buffers are copied whole and terminated here.
    memcpy(blankLayout.logo, settings->getBlankLogo(), sizeof(blankLayout.logo));
    blankLayout.logo[_countof(blankLayout.logo) - 1] = '\0';
    memcpy(blankLayout.text, settings->getBlankText(), sizeof(blankLayout.text));
    blankLayout.text[_countof(blankLayout.text) - 1] = L'\0';
    blankLayout.background = settings->getBlankBackground();
    blankLayout.textColor = settings->getBlankTextColor();
    MultiByteToWideChar(CP_ACP, 0, settings->getBlankFont(), -1, blankLayout.font, _countof(blankLayout.font));
    blankLayout.font[_countof(blankLayout.font) - 1] = L'\0';
    blankLayout.fontSize = settings->getBlankFontSize();
    blankLayout.enabled = blankLayout.logo[0] != '\0' || blankLayout.text[0] != L'\0' || settings->getBlankTextFileSet();
    blankLayout.useLogo = false;
}

bool LoadBlankLogo()
{
    if (blankLayout.logo[0] == '\0')
        return false;

    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    InitOnceExecuteOnce(&blankLogoOnce, DecodeBlankLogo, blankLayout.logo, NULL);
    if (hr == S_OK || hr == S_FALSE)
        CoUninitialize();

    blankLayout.useLogo = blankLogo != NULL && strcmp(blankLogoPath, blankLayout.logo) == 0;
    return blankLayout.useLogo;
}

struct PaintContext {
    HDC hdc;
    HDC logoDC;
    POINT origin;
};

template <typename Visit>
void ForEachBlankLine(const wchar_t* text, Visit visit)
{
    const wchar_t* line = text;
    for (;;) {
        const wchar_t* end = wcschr(line, L'\n');
        visit(line, end != NULL ? static_cast<int>(end - line) : static_cast<int>(wcslen(line)));
        if (end == NULL)
            return;
        line = end + 1;
    }
}

// CT_CTYPE2 values are enumerated, not bit flags.
bool IsRightToLeftLine(const wchar_t* line, int length)
{
    WORD types[256];
    for (int start = 0; start < length; start += _countof(types)) {
        int count = (std::min)(length - start, static_cast<int>(_countof(types)));
        if (!GetStringTypeW(CT_CTYPE2, line + start, count, types))
            return false;
        for (int index = 0; index < count; index++) {
            if (types[index] == C2_RIGHTTOLEFT)
                return true;
            if (types[index] == C2_LEFTTORIGHT)
                return false;
        }
    }
    return false;
}

UINT BlankLineFormat(const wchar_t* line, int length)
{
    UINT format = DT_CENTER | DT_WORDBREAK | DT_NOPREFIX;
    if (IsRightToLeftLine(line, length))
        format |= DT_RTLREADING;
    return format;
}

// DrawTextW measures an empty string as zero height, so an empty line takes one text row.
int BlankLineHeight(HDC hdc, const wchar_t* line, int length, int width, int emptyHeight)
{
    if (length == 0)
        return emptyHeight;
    RECT measure = { 0, 0, width, 0 };
    DrawTextW(hdc, line, length, &measure, BlankLineFormat(line, length) | DT_CALCRECT);
    return measure.bottom - measure.top;
}

BOOL CALLBACK PaintBlankMonitor(HMONITOR, HDC, LPRECT monitorRect, LPARAM param)
{
    const PaintContext* context = reinterpret_cast<const PaintContext*>(param);
    HDC hdc = context->hdc;
    RECT monitor = *monitorRect;
    OffsetRect(&monitor, -context->origin.x, -context->origin.y);
    int monitorWidth = monitor.right - monitor.left;
    int monitorHeight = monitor.bottom - monitor.top;

    int fontHeight = blankLayout.fontSize > 0 ? blankLayout.fontSize : monitorHeight * 6 / 100;
    HFONT font = CreateFontW(-fontHeight, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, blankLayout.font);
    HGDIOBJ oldFont = SelectObject(hdc, font);

    TEXTMETRICW metrics = {};
    GetTextMetricsW(hdc, &metrics);

    int textWidth = monitorWidth * 90 / 100;
    int textHeight = 0;
    bool hasText = false;
    ForEachBlankLine(blankLayout.text, [&](const wchar_t* line, int length) {
        textHeight += BlankLineHeight(hdc, line, length, textWidth, metrics.tmHeight);
        hasText = hasText || length > 0;
    });
    if (!hasText)
        textHeight = 0;

    int gap = (context->logoDC != NULL && hasText) ? metrics.tmHeight : 0;
    int logoWidth = 0;
    int logoHeight = 0;
    if (context->logoDC != NULL) {
        int maxWidth = monitorWidth * 80 / 100;
        int maxHeight = (std::min)(monitorHeight * 40 / 100, monitorHeight * 90 / 100 - textHeight - gap);
        if (maxWidth > 0 && maxHeight > 0) {
            logoWidth = blankLogoWidth;
            logoHeight = blankLogoHeight;
            if (logoWidth > maxWidth) {
                logoHeight = MulDiv(logoHeight, maxWidth, logoWidth);
                logoWidth = maxWidth;
            }
            if (logoHeight > maxHeight) {
                logoWidth = MulDiv(logoWidth, maxHeight, logoHeight);
                logoHeight = maxHeight;
            }
        }
        if (logoWidth <= 0 || logoHeight <= 0) {
            logoWidth = logoHeight = 0;
            gap = 0;
        }
    }

    int blockHeight = logoHeight + gap + textHeight;
    int top = (std::max<LONG>)(monitor.top, monitor.top + (monitorHeight - blockHeight) / 2);

    if (logoHeight > 0) {
        BLENDFUNCTION blend = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
        GdiAlphaBlend(hdc, monitor.left + (monitorWidth - logoWidth) / 2, top, logoWidth, logoHeight,
            context->logoDC, 0, 0, blankLogoWidth, blankLogoHeight, blend);
        top += logoHeight + gap;
    }

    if (hasText) {
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, blankLayout.textColor);
        int textLeft = monitor.left + (monitorWidth - textWidth) / 2;
        ForEachBlankLine(blankLayout.text, [&](const wchar_t* line, int length) {
            int lineHeight = BlankLineHeight(hdc, line, length, textWidth, metrics.tmHeight);
            if (length > 0 && top < monitor.bottom) {
                RECT lineRect = { textLeft, top, textLeft + textWidth, (std::min<LONG>)(top + lineHeight, monitor.bottom) };
                DrawTextW(hdc, line, length, &lineRect, BlankLineFormat(line, length));
            }
            top += lineHeight;
        });
    }

    SelectObject(hdc, oldFont);
    DeleteObject(font);
    return TRUE;
}

void PaintBlankLayout(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);

    RECT client;
    GetClientRect(hwnd, &client);
    HBRUSH background = CreateSolidBrush(blankLayout.background);
    FillRect(hdc, &client, background);
    DeleteObject(background);

    PaintContext context = {};
    context.hdc = hdc;
    ClientToScreen(hwnd, &context.origin);
    HGDIOBJ oldLogo = NULL;
    if (blankLayout.useLogo) {
        context.logoDC = CreateCompatibleDC(hdc);
        oldLogo = SelectObject(context.logoDC, blankLogo);
        if (oldLogo == NULL) {
            DeleteDC(context.logoDC);
            context.logoDC = NULL;
        }
    }

    EnumDisplayMonitors(NULL, NULL, PaintBlankMonitor, reinterpret_cast<LPARAM>(&context));

    if (context.logoDC != NULL) {
        SelectObject(context.logoDC, oldLogo);
        DeleteDC(context.logoDC);
    }
    EndPaint(hwnd, &ps);
}

}

static void cover_virtual_screen(HWND hwnd)
{
    int x = GetSystemMetrics(SM_XVIRTUALSCREEN);
    int y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int cx = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    int cy = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    SetWindowPos(hwnd, HWND_TOPMOST, x, y, cx, cy, SWP_FRAMECHANGED | SWP_NOACTIVATE);
}

LRESULT CALLBACK  LayeredWindows::WndProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
    switch (uMsg) {
    case WM_CREATE:
        SetTimer(hwnd, 100, 20, NULL);
        break;
    case WM_TIMER:
        if (wParam == 100)
            SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        break;
    case WM_DISPLAYCHANGE:
        cover_virtual_screen(hwnd);
        InvalidateRect(hwnd, NULL, TRUE);
        break;
    case WM_ERASEBKGND:
        if (blankLayout.enabled)
            return 1;
        DoSDKEraseBkGnd2((HDC)wParam, RGB(0, 0, 0));
        return true;
    case WM_PAINT:
        if (!blankLayout.enabled)
            return DefWindowProc(hwnd, uMsg, wParam, lParam);
        PaintBlankLayout(hwnd);
        break;
    case WM_CTLCOLORSTATIC:
        SetBkMode((HDC)wParam, TRANSPARENT);
        return (LONG_PTR)GetStockObject(NULL_BRUSH);
    case WM_DESTROY:
        KillTimer(hwnd, 100);
        PostQuitMessage(0);
        break;
    default:
        return DefWindowProc(hwnd, uMsg, wParam, lParam);
    }
    return 0;
}

HWND LayeredWindows::create_black_window(void)
{
    WNDCLASSEX wndClass;
    ZeroMemory(&wndClass, sizeof(wndClass));
    wndClass.cbSize = sizeof(wndClass);
    wndClass.style = CS_HREDRAW | CS_VREDRAW;
    wndClass.lpfnWndProc = WndProc;
    wndClass.cbClsExtra = 0;
    wndClass.cbWndExtra = 0;
    wndClass.hInstance = hInst;
    wndClass.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    wndClass.hIconSm = NULL;
    wndClass.hCursor = LoadCursor(NULL, IDC_ARROW);
    wndClass.hbrBackground = (HBRUSH)GetStockObject(GRAY_BRUSH);
    wndClass.lpszMenuName = NULL;
    wndClass.lpszClassName = NXVNC_BLACKSCREEN_CLASS;
    RegisterClassEx(&wndClass);

    HWND hwnd = CreateWindowEx(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, NXVNC_BLACKSCREEN_CLASS, NXVNC_BLACKSCREEN_CLASS,
        WS_POPUP | WS_CLIPSIBLINGS | WS_CLIPCHILDREN,
        GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
        GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN),
        NULL, NULL, hInst, NULL);
    if (hwnd == NULL)
        return NULL;
    typedef DWORD(WINAPI* PSLWA)(HWND, DWORD, BYTE, DWORD);

    PSLWA pSetLayeredWindowAttributes = NULL;
    HMODULE hDLL = LoadLibrary("user32");
    if (hDLL) pSetLayeredWindowAttributes = (PSLWA)GetProcAddress(hDLL, "SetLayeredWindowAttributes");

#ifndef _X64
    LONG style = GetWindowLong(hwnd, GWL_STYLE);
    style = GetWindowLong(hwnd, GWL_STYLE);
    style &= ~(WS_DLGFRAME | WS_THICKFRAME);
    SetWindowLong(hwnd, GWL_STYLE, style);
#else
    LONG_PTR style = GetWindowLongPtr(hwnd, GWL_STYLE);
    style = GetWindowLongPtr(hwnd, GWL_STYLE);
    style &= ~(WS_DLGFRAME | WS_THICKFRAME);
    SetWindowLongPtr(hwnd, GWL_STYLE, style);
#endif

    if (pSetLayeredWindowAttributes != NULL) {
#ifndef _X64
        SetWindowLong(hwnd, GWL_EXSTYLE, GetWindowLong(hwnd, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT);
#else
        SetWindowLongPtr(hwnd, GWL_EXSTYLE, GetWindowLongPtr(hwnd, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT);
#endif
        pSetLayeredWindowAttributes(hwnd, RGB(255, 255, 255), 255, LWA_ALPHA);
    }
    cover_virtual_screen(hwnd);
    if (VNC_OSVersion::getInstance()->OS_WIN10_TRANS)
        SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE);
    return hwnd;
}

DWORD WINAPI LayeredWindows::BlackWindow(LPVOID lpParam)
{
    HDESK desktop;
    desktop = OpenInputDesktop(0, FALSE,
        DESKTOP_CREATEMENU | DESKTOP_CREATEWINDOW |
        DESKTOP_ENUMERATE | DESKTOP_HOOKCONTROL |
        DESKTOP_WRITEOBJECTS | DESKTOP_READOBJECTS |
        DESKTOP_SWITCHDESKTOP | GENERIC_WRITE
    );

    HDESK old_desktop = GetThreadDesktop(GetCurrentThreadId());
    DWORD dummy{};

    char new_name[256]{};
    if (desktop) {
        GetUserObjectInformation(desktop, UOI_NAME, &new_name, 256, &dummy);
        SetThreadDesktop(desktop);
    }

    const unsigned int start = static_cast<unsigned int>(reinterpret_cast<uintptr_t>(lpParam));
    LoadBlankLayout();
    HWND window = create_black_window();
    if (window != NULL) {
        LoadBlankLogo();
        bool cancelled;
        HWND replaced = NULL;
        {
            std::lock_guard<std::mutex> lock(blackWindowLock);
            cancelled = start != blackWindowStart;
            if (!cancelled) {
                replaced = blackWindow;
                blackWindow = window;
            }
        }
        if (replaced != NULL)
            PostMessage(replaced, WM_CLOSE, 0, 0);
        if (cancelled) {
            DestroyWindow(window);
            window = NULL;
        }
    }
    if (window != NULL) {
        // Outside the lock: ShowWindow can wait on another thread. A close posted
        // from now on is handled by the loop below.
        ShowWindow(window, SW_SHOWNOACTIVATE);
        MSG msg;
        while (GetMessage(&msg, 0, 0, 0) != 0)
        {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
        std::lock_guard<std::mutex> lock(blackWindowLock);
        if (blackWindow == window)
            blackWindow = NULL;
    }
    vnclog.Print(LL_INTERR, VNCLOG("end BlackWindow \n"));
    SetThreadDesktop(old_desktop);
    if (desktop) CloseDesktop(desktop);

    return 0;
}

LRESULT CALLBACK LayeredWindows::WndBorderProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam)
{
    PAINTSTRUCT ps;
    HDC hdc;
    switch (uMsg) {
    case WM_PAINT: {
        HGDIOBJ original = NULL;
        hdc = BeginPaint(hwnd, &ps);
        original = SelectObject(hdc, GetStockObject(DC_PEN));       
        SelectObject(hdc, hPen);
        SelectObject(hdc, hFont);

        RECT frame;
        GetClientRect(hwnd, &frame);
        Rectangle(hdc, frame.left, frame.top, frame.right, frame.bottom);
        SetTextColor(hdc, RGB(255, 0, 0));
        SetBkMode(hdc, TRANSPARENT);
        
        if (set_OSD) {
            RECT rc;
            GetClientRect(hwnd, &rc);
            rc.left += 10;
            rc.top += 10;
            DrawText(hdc, infoMsg, strlen(infoMsg), &rc, DT_LEFT);
        }

        SelectObject(hdc, original);
        DeleteObject(hPen);
        EndPaint(hwnd, &ps);
    }
                 break;
    case WM_CLOSE:        
        DestroyWindow(hwnd);
        break;
    case WM_DESTROY:
        PostQuitMessage(0);
        break;
    default:
        return DefWindowProc(hwnd, uMsg, wParam, lParam);
    }
    return 0;
}

DWORD WINAPI LayeredWindows::BorderWindow(LPVOID lpParam)
{
    Sleep(1000);
    HDESK desktop;
    desktop = OpenInputDesktop(0, FALSE,
        DESKTOP_CREATEMENU | DESKTOP_CREATEWINDOW |
        DESKTOP_ENUMERATE | DESKTOP_HOOKCONTROL |
        DESKTOP_WRITEOBJECTS | DESKTOP_READOBJECTS |
        DESKTOP_SWITCHDESKTOP | GENERIC_WRITE
    );

    HDESK old_desktop = GetThreadDesktop(GetCurrentThreadId());
    DWORD dummy{};

    char new_name[256]{};
    if (desktop) {
        GetUserObjectInformation(desktop, UOI_NAME, &new_name, 256, &dummy);
        SetThreadDesktop(desktop);
    }

    create_border_window(rect);
    MSG msg;
    while (GetMessage(&msg, 0, 0, 0) != 0)
    {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    SetThreadDesktop(old_desktop);
    if (desktop) CloseDesktop(desktop);

    return 0;
}

bool LayeredWindows::create_border_window(RECT rect)
{    
    WNDCLASSEX wndClass;
    ZeroMemory(&wndClass, sizeof(wndClass));
    wndClass.cbSize = sizeof(wndClass);
    wndClass.style = CS_HREDRAW | CS_VREDRAW;
    wndClass.lpfnWndProc = WndBorderProc;
    wndClass.cbClsExtra = 0;
    wndClass.cbWndExtra = 0;
    wndClass.hInstance = hInst;
    wndClass.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    wndClass.hIconSm = NULL;
    wndClass.hCursor = LoadCursor(NULL, IDC_ARROW);
    wndClass.hbrBackground = CreateSolidBrush(RGB(255, 255, 255));
    wndClass.lpszMenuName = NULL;
    wndClass.lpszClassName = NXVNC_BORDERSCREEN_CLASS;

    RegisterClassEx(&wndClass);
    hwnd = CreateWindowEx(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, NXVNC_BORDERSCREEN_CLASS, NXVNC_BORDERSCREEN_CLASS,
        WS_POPUP | WS_CLIPSIBLINGS | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left, rect.bottom - rect.top, NULL, NULL, hInst, NULL);
    typedef DWORD(WINAPI* PSLWA)(HWND, DWORD, BYTE, DWORD);

    PSLWA pSetLayeredWindowAttributes = NULL;
    HMODULE hDLL = LoadLibrary("user32");
    if (hDLL) pSetLayeredWindowAttributes = (PSLWA)GetProcAddress(hDLL, "SetLayeredWindowAttributes");

#ifndef _X64
    LONG style = GetWindowLong(hwnd, GWL_STYLE);
    style = GetWindowLong(hwnd, GWL_STYLE);
    style &= ~(WS_DLGFRAME | WS_THICKFRAME);
    SetWindowLong(hwnd, GWL_STYLE, style);
#else
    LONG_PTR style = GetWindowLongPtr(hwnd, GWL_STYLE);
    style = GetWindowLongPtr(hwnd, GWL_STYLE);
    style &= ~(WS_DLGFRAME | WS_THICKFRAME);
    SetWindowLongPtr(hwnd, GWL_STYLE, style);
#endif

    if (pSetLayeredWindowAttributes != NULL) {
#ifndef _X64
        SetWindowLong(hwnd, GWL_EXSTYLE, GetWindowLong(hwnd, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT);
#else
        SetWindowLongPtr(hwnd, GWL_EXSTYLE, GetWindowLongPtr(hwnd, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TRANSPARENT);
#endif
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    }
    if (pSetLayeredWindowAttributes != NULL)
        pSetLayeredWindowAttributes(hwnd, RGB(255, 255, 255), 0, LWA_COLORKEY);
    SetWindowPos(hwnd, HWND_TOPMOST, rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top, SWP_FRAMECHANGED | SWP_NOACTIVATE);
    if (VNC_OSVersion::getInstance()->OS_WIN10_TRANS)
        SetWindowDisplayAffinity(hwnd, WDA_EXCLUDEFROMCAPTURE);
    return true;
}

bool LayeredWindows::SetBlankMonitor(bool enabled, bool blankMonitorEnabled, bool black_window_active, bool &screen_in_powersave, HWND hwnd)
{
    // Also Turn Off the Monitor if allowed ("Blank Screen", "Blank Monitor")
    if (blankMonitorEnabled)
    {

        if ((!VNC_OSVersion::getInstance()->OS_WIN10_TRANS && VNC_OSVersion::getInstance()->OS_WIN10)
            || VNC_OSVersion::getInstance()->OS_WIN8)
        {
            if (enabled) {
                SendMessage(hwnd, WM_SYSCOMMAND, SC_MONITORPOWER, (LPARAM)2);
                screen_in_powersave = true;
            }
            else {
                SendMessage(hwnd, WM_SYSCOMMAND, SC_MONITORPOWER, (LPARAM)-1);
                screen_in_powersave = false;
                //win8 require mouse move
                mouse_event(MOUSEEVENTF_MOVE, 0, 1, 0, NULL);
                Sleep(40);
                mouse_event(MOUSEEVENTF_MOVE, 0, -1, 0, NULL);
                //Just in case video driver state was changed
                CloseBlackWindow();
                black_window_active = false;
                VNC_OSVersion::getInstance()->ResetAero();
            }

        }
        else {
            if (enabled) {
                if (VNC_OSVersion::getInstance()->OS_AERO_ON)
                    VNC_OSVersion::getInstance()->DisableAero();

                unsigned int start;
                {
                    std::lock_guard<std::mutex> lock(blackWindowLock);
                    start = ++blackWindowStart;
                }
                HANDLE ThreadHandle2 = NULL;
                DWORD dwTId;
                ThreadHandle2 = CreateThread(NULL, 0, BlackWindow, reinterpret_cast<LPVOID>(static_cast<uintptr_t>(start)), 0, &dwTId);
                if (ThreadHandle2)
                    CloseHandle(ThreadHandle2);
                black_window_active = true;
            }
            else {
                CloseBlackWindow();
                black_window_active = false;
                VNC_OSVersion::getInstance()->ResetAero();
            }

        }
    }
    return black_window_active;
}

void LayeredWindows::CloseBlackWindow()
{
    HWND window;
    {
        std::lock_guard<std::mutex> lock(blackWindowLock);
        ++blackWindowStart;
        window = blackWindow;
        blackWindow = NULL;
    }
    if (window != NULL)
        PostMessage(window, WM_CLOSE, 0, 0);
}

void LayeredWindows::SetBorderWindow(bool enabled, RECT rect, char* infoMsg, bool set_OSD)
{
    strcpy_s(this->infoMsg, infoMsg);
    this->rect = rect;
    this->set_OSD = set_OSD;
    if (enabled) {
        HANDLE ThreadHandle2 = NULL;
        DWORD dwTId;
        ThreadHandle2 = CreateThread(NULL, 0, BorderWindow, NULL, 0, &dwTId);
        if (ThreadHandle2)
            CloseHandle(ThreadHandle2);
    }
    else {
        HWND Blackhnd = FindWindow((NXVNC_BORDERSCREEN_CLASS), 0);
        if (Blackhnd)
            PostMessage(Blackhnd, WM_CLOSE, 0, 0);
    }
}

