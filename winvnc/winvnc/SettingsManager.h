// This file is part of UltraVNC
// https://github.com/ultravnc/UltraVNC
// https://uvnc.com/
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// SPDX-FileCopyrightText: Copyright (C) 2002-2025 UltraVNC Team Members. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999-2002 Vdacc-VNC & eSVNC Projects. All Rights Reserved.
//


#pragma once
#include "stdhdrs.h"
#include "common/inifile.h"
#include "rfb.h"
#include <atomic>

#define MAXPWLEN 8
#define MAXMSPWLEN 32

constexpr DWORD kBlankTextFileMaxBytes = 16384;
constexpr size_t kBlankTextCapacity = kBlankTextFileMaxBytes + 1;

class SettingsManager
{
public:
	static SettingsManager* getInstance();

	void Initialize(char* configFile);
	void load();
	// Unmarked records are preserved from the current file, even if they
	// changed since Initialize. Other dialog settings are always written.
	struct Changes {
		bool password = false;
		bool viewOnlyPassword = false;
		bool authHosts = false;
		bool blankText = false;
	};
	// ERROR_SUCCESS or a Win32 error code. iniSaved with an error: only the blank-screen text was not saved.
	DWORD save(Changes changes, bool& iniSaved);
	static constexpr size_t AuthHostsSize = 1280;

	BOOL getSecure() { return m_pref_Secure; };
	char* getAccept_reject_mesg() { return m_pref_accept_reject_mesg; };
	BOOL getPrimary() { return m_pref_Primary; };
	BOOL getSecondary() { return m_pref_Secondary; };
	void setPrimary(BOOL value) { m_pref_Primary = value;};
	void setSecondary(BOOL value) { m_pref_Secondary = value;};
	BOOL getEnableBlankMonitor() { return m_pref_EnableBlankMonitor; };
	BOOL getBlankInputsOnly() { return m_pref_BlankInputsOnly; };
	BOOL getBlankOnConnect() { return m_pref_BlankOnConnect; };
	const char* getBlankLogo() { return m_pref_BlankLogo; };
	const wchar_t* getBlankText() { return m_pref_BlankText; };
	bool getBlankTextFileSet() { return m_pref_BlankTextFileSet; };
	bool getBlankTextUnreadable() { return m_pref_BlankTextUnreadable; };
	COLORREF getBlankBackground() { return m_pref_BlankBackground; };
	COLORREF getBlankTextColor() { return m_pref_BlankTextColor; };
	const char* getBlankFont() { return m_pref_BlankFont; };
	int getBlankFontSize() { return m_pref_BlankFontSize; };
	int getDefaultScale() { return m_pref_DefaultScale; };
	UINT getQuerySetting() { return m_pref_QuerySetting; };
	UINT getQueryTimeout() { return m_pref_QueryTimeout; };
	UINT getQueryDisableTime() { return m_pref_QueryDisableTime; };
	UINT getQueryAccept() { return m_pref_QueryAccept; };
	UINT getMaxViewerSetting() { return m_pref_MaxViewerSetting; };
	UINT getMaxViewers() { return m_pref_MaxViewers; };
	BOOL getCollabo() { return m_pref_Collabo; };
	BOOL getFrame() { return m_pref_Frame; };
	BOOL getNotification() { return m_pref_Notification; };
	BOOL getOSD() { return m_pref_OSD; };
	int getNotificationSelection() { return m_pref_NotificationSelection; };
	UINT getIdleTimeout() { return m_pref_IdleTimeout; };
	BOOL getRemoveWallpaper() { return m_pref_RemoveWallpaper; };
	BOOL getRemoveFontSmoothing() { return m_pref_RemoveFontSmoothing; };
	BOOL getRemoveEffects() { return m_pref_RemoveEffects; };
	BOOL getEnableConnections() { return m_pref_EnableConnection; };
	void setEnableConnections(bool value) { m_pref_EnableConnection = value; };
	BOOL getEnableRemoteInputs() { return m_pref_EnableRemoteInputs; };
	BOOL getDisableLocalInputs() { return m_pref_DisableLocalInputs; };
	BOOL getEnableJapInput() { return m_pref_EnableJapInput; };
	BOOL getForceCursorShape() { return m_pref_ForceCursorShape; };
	BOOL getEnableUnicodeInput() { return m_pref_EnableUnicodeInput; };
	BOOL getClearconsole() { return m_pref_clearconsole; };
	char* getPasswd() { return m_pref_passwd; };
	char* getPasswdViewOnly() { return m_pref_passwdViewOnly; };
	bool isPasswdSet() const;
	bool isPasswdViewOnlySet() const;
	BOOL getAutoPortSelect() { return m_pref_AutoPortSelect; };
	LONG getPortNumber() { return m_pref_PortNumber; };
	int getLockSettings() { return m_pref_LockSettings; };
	void setAccept_reject_mesg(char* value) { strcpy_s(m_pref_accept_reject_mesg, value); };
	BOOL getDebugMode() { return m_pref_DebugMode; };
	void setDebugMode(BOOL value) { m_pref_DebugMode = value; };

	int getDebugLevel() { return m_pref_DebugLevel; };
	void setDebugLevel(int value) { m_pref_DebugLevel = value; };
	char* getDebugPath() { return m_pref_DebugPath; };
	BOOL getAllowLoopback() { return m_pref_AllowLoopback; };
	BOOL getAuthRequired() { return m_pref_AuthRequired; };
	void setAuthRequired(BOOL value) { m_pref_AuthRequired = value; };
	char* getAuthhosts() { return m_pref_authhosts; };
	BOOL getRdpmode() { return m_pref_Rdpmode; };
	BOOL getnoscreensaver() { return m_pref_Noscreensaver; };
	BOOL getLoopbackOnly() { return m_pref_LoopbackOnly; };
	int getConnectPriority() { return m_pref_ConnectPriority; };
	int getkeepAliveInterval() { return m_pref_keepAliveInterval; };
	int getIdleInputTimeout() { return m_pref_IdleInputTimeout; };
	BOOL getQueryIfNoLogon() { return m_pref_QueryIfNoLogon; };
	UINT getSENDBUFFER_EX() { return G_SENDBUFFER_EX; };

	void setQueryIfNoLogon(BOOL value) { m_pref_QueryIfNoLogon = value; };
	void setSecure(BOOL value) { m_pref_Secure = value; };
	void setRdpmode(BOOL value) { m_pref_Rdpmode = value; };
	void setNoScreensaver(BOOL value) { m_pref_Noscreensaver = value; };
	void setAutoPortSelect(BOOL value) { m_pref_AutoPortSelect = value; };
	void setPortNumber(LONG port) { m_pref_PortNumber = port; };


	void setAuthhosts(char* value) { strcpy_s(m_pref_authhosts, value); };

	void setEnableRemoteInputs(BOOL value) { m_pref_EnableRemoteInputs = value; };
	void setDisableLocalInputs(BOOL value) { m_pref_DisableLocalInputs = value; };
	void setEnableJapInput(BOOL value) { m_pref_EnableJapInput = value; };
	void setForceCursorShape(BOOL value) { m_pref_ForceCursorShape = value; };
	void setEnableUnicodeInput(BOOL value) { m_pref_EnableUnicodeInput = value; };
	void setLoopbackOnly(BOOL value) { m_pref_LoopbackOnly = value; if (value) setAllowLoopback(true);};
	void setAllowLoopback(BOOL value) { m_pref_AllowLoopback = value; };
	void setQuerySetting(UINT value) { m_pref_QuerySetting = value; };
	void setConnectPriority(int value) { m_pref_ConnectPriority = value; };
	void setQueryDisableTime(UINT value) { m_pref_QueryDisableTime = value; };
	void setQueryTimeout(UINT value) { m_pref_QueryTimeout = value; };
	void setDebugPath(char* value) { strcpy_s(m_pref_DebugPath, value);};

	void setMaxViewers(UINT value) { m_pref_MaxViewers = value; };
	void setCollabo(BOOL value) { m_pref_Collabo = value; };
	void setMaxViewerSetting(UINT value) { m_pref_MaxViewerSetting = value; };
	void setQueryAccept(UINT value) { m_pref_QueryAccept = value; };

	void setLockSettings(int value) { m_pref_LockSettings = value; };
	void setRemoveWallpaper(BOOL value) { m_pref_RemoveWallpaper = value; };
	void setFrame(BOOL value) { m_pref_Frame = value; };
	void setNotification(BOOL value) { m_pref_Notification = value; };
	void setNotificationSelection(int value) { m_pref_NotificationSelection = value; };
	void setOSD(BOOL value) { m_pref_OSD = value; };

	void setEnableBlankMonitor(BOOL value) { m_pref_EnableBlankMonitor = value; };
	void setBlankInputsOnly(BOOL value) { m_pref_BlankInputsOnly = value; };
	void setBlankOnConnect(BOOL value) { m_pref_BlankOnConnect = value; };
	// BlankLogo and BlankTextFile as written in the INI; getBlankLogo is resolved against its folder.
	const char* getBlankLogoSetting() { return m_pref_BlankLogoSetting; };
	void setBlankLogoSetting(const char* value) { strncpy_s(m_pref_BlankLogoSetting, value, _TRUNCATE); };
	const char* getBlankTextFileSetting() { return m_pref_BlankTextFileSetting; };
	// Written to BlankTextFile (blank.txt next to the INI when unset) by save with Changes.blankText.
	void setBlankText(const wchar_t* value) { wcsncpy_s(m_pref_BlankText, value, _TRUNCATE); };
	void setBlankBackground(COLORREF value) { m_pref_BlankBackground = value; };
	void setBlankTextColor(COLORREF value) { m_pref_BlankTextColor = value; };
	void setBlankFont(const char* value) { strncpy_s(m_pref_BlankFont, value, _TRUNCATE); };
	void setBlankFontSize(int value) { m_pref_BlankFontSize = value; };

	// An encrypted record is 8 binary bytes and may start with a zero byte.
	void setPasswd(const char* record) { memcpy(m_pref_passwd, record, MAXPWLEN); }
	void setPasswdViewOnly(const char* record) { memcpy(m_pref_passwdViewOnly, record, MAXPWLEN); }
	void clearPasswd() { memset(m_pref_passwd, 0, sizeof(m_pref_passwd)); }
	void clearPasswdViewOnly() { memset(m_pref_passwdViewOnly, 0, sizeof(m_pref_passwdViewOnly)); }

	void setDefaultScale(int value) { m_pref_DefaultScale = value; };

	void setkeepAliveInterval(int secs);
	void setIdleTimeout(int secs);
	void setIdleInputTimeout(int secs);

	void EnableServerStateUpdates(bool newstate) { m_pref_fEnableStateUpdates = newstate; }
	bool DoServerStateUpdates() { return m_pref_fEnableStateUpdates; }
	void EnableKeepAlives(bool newstate) { m_pref_fEnableKeepAlive = newstate; }
	bool DoKeepAlives() { return m_pref_fEnableKeepAlive; }
	BOOL RunningFromExternalService() { return m_pref_fRunningFromExternalService; };
	void setRunningFromExternalService(BOOL fEnabled);
	BOOL RunningFromExternalServiceRdp() { return m_pref_fRunningFromExternalServiceRdp; };
	void setRunningFromExternalServiceRdp(BOOL fEnabled) { m_pref_fRunningFromExternalServiceRdp = fEnabled; };
	void AutoRestartFlag(BOOL fOn) { m_pref_fAutoRestart = fOn; };
	BOOL AutoRestartFlag() { return m_pref_fAutoRestart; };


	void setMaxCpu(int value) { m_pref_MaxCpu = value; };
	int getMaxCpu() { return m_pref_MaxCpu; };
	void setMaxFPS(int value) { m_pref_MaxFPS = value < 1 ? 1 : value; };
	int getMaxFPS() { return m_pref_MaxFPS; };

	// Whether or not to allow connections from the local machine
	void setIPV6(BOOL ok) { m_pref_ipv6_allowed = ok; };
	BOOL getIPV6() { return m_pref_ipv6_allowed; };

	char* getAlternateShell() { return m_pref_alternateShell; };

private:
	SettingsManager();
	static SettingsManager* s_instance;
	void setDefaults();
	bool writeSettings(IniFile& target, Changes changes, char* blankTextFile);
	IniFile iniFile;

	int     m_pref_keepAliveInterval;
	int		m_pref_IdleInputTimeout;
	char m_pref_accept_reject_mesg[512];
	BOOL m_pref_EnableConnection;

	BOOL m_pref_AutoPortSelect;
	LONG m_pref_PortNumber;
	char m_pref_passwd[MAXPWLEN];
	char m_pref_passwdViewOnly[MAXPWLEN];
	UINT m_pref_QuerySetting;
	UINT m_pref_QueryIfNoLogon;
	UINT m_pref_QueryAccept;
	UINT m_pref_QueryTimeout;
	UINT m_pref_QueryDisableTime;
	UINT m_pref_IdleTimeout;
	UINT m_pref_MaxViewerSetting;
	UINT m_pref_MaxViewers;
	BOOL m_pref_Collabo;
	BOOL m_pref_RemoveWallpaper;
	BOOL m_pref_RemoveEffects;
	BOOL m_pref_RemoveFontSmoothing;
	BOOL m_pref_EnableRemoteInputs;
	int m_pref_LockSettings;
	std::atomic<BOOL> m_pref_DisableLocalInputs;
	BOOL m_pref_EnableJapInput;
	BOOL m_pref_ForceCursorShape;
	BOOL m_pref_EnableUnicodeInput;
	BOOL m_pref_clearconsole;
	BOOL m_pref_EnableBlankMonitor;
	BOOL m_pref_BlankInputsOnly;
	BOOL m_pref_BlankOnConnect;
	char m_pref_BlankLogo[MAX_PATH * 4];
	char m_pref_BlankLogoSetting[MAX_PATH * 4];
	char m_pref_BlankTextFileSetting[MAX_PATH * 4];
	wchar_t m_pref_BlankText[kBlankTextCapacity];
	bool m_pref_BlankTextFileSet;
	bool m_pref_BlankTextUnreadable;
	COLORREF m_pref_BlankBackground;
	COLORREF m_pref_BlankTextColor;
	char m_pref_BlankFont[LF_FACESIZE];
	int m_pref_BlankFontSize;
	int  m_pref_DefaultScale;
	BOOL m_pref_Secure;
	BOOL m_pref_Primary;
	BOOL m_pref_Secondary;
	BOOL m_pref_Frame;
	BOOL m_pref_Notification;
	BOOL m_pref_OSD;
	int	m_pref_NotificationSelection;
	BOOL m_pref_Rdpmode;
	BOOL m_pref_Noscreensaver;
	BOOL m_pref_LoopbackOnly;
	BOOL m_pref_AllowLoopback;
	BOOL m_pref_AuthRequired;
	int m_pref_ConnectPriority;
	char m_pref_authhosts[AuthHostsSize];

	BOOL m_pref_DebugMode;
	char m_pref_DebugPath[512];
	int m_pref_DebugLevel;
	unsigned int G_SENDBUFFER_EX;
	bool m_pref_fEnableStateUpdates;
	bool m_pref_fEnableKeepAlive;
	BOOL m_pref_fRunningFromExternalService;
	BOOL m_pref_fRunningFromExternalServiceRdp;
	BOOL m_pref_fAutoRestart;


	LONG m_pref_MaxCpu;
	std::atomic<LONG> m_pref_MaxFPS;
	BOOL m_pref_ipv6_allowed;

	char m_pref_alternateShell[1024];
	char m_pref_language[16];

public:
	void setLanguage(const char* value) { strncpy_s(m_pref_language, value, 15); m_pref_language[15] = '\0'; }
	const char* getLanguage() { return m_pref_language; }
};

extern SettingsManager* settings;
