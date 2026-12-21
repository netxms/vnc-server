// This file is part of UltraVNC
// https://github.com/ultravnc/UltraVNC
// https://uvnc.com/
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// SPDX-FileCopyrightText: Copyright (C) 2002-2025 UltraVNC Team Members. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999-2002 Vdacc-VNC & eSVNC Projects. All Rights Reserved.
//


#include "SettingsManager.h"
#include <common/rfb.h>
#include "vncpasswd.h"
#include <string>

SettingsManager* SettingsManager::s_instance = NULL;
SettingsManager* settings = nullptr;

namespace {
	const COLORREF kDefaultBlankBackground = RGB(0xFF, 0xFF, 0xFF);
	const COLORREF kDefaultBlankTextColor = RGB(0x1F, 0x2A, 0x5C);

	int HexDigit(char value)
	{
		if (value >= '0' && value <= '9')
			return value - '0';
		if (value >= 'a' && value <= 'f')
			return value - 'a' + 10;
		if (value >= 'A' && value <= 'F')
			return value - 'A' + 10;
		return -1;
	}

	COLORREF ParseBlankColor(const char* value, COLORREF defaultValue)
	{
		if (strlen(value) != 6)
			return defaultValue;

		int digits[6];
		for (int index = 0; index < 6; index++) {
			digits[index] = HexDigit(value[index]);
			if (digits[index] < 0)
				return defaultValue;
		}

		return RGB(
			(digits[0] << 4) | digits[1],
			(digits[2] << 4) | digits[3],
			(digits[4] << 4) | digits[5]);
	}

	bool IsAbsoluteBlankPath(const char* path)
	{
		const bool hasDriveLetter =
			((path[0] >= 'A' && path[0] <= 'Z') ||
			 (path[0] >= 'a' && path[0] <= 'z')) &&
			path[1] == ':';
		return hasDriveLetter || path[0] == '\\' || path[0] == '/';
	}

	void ResolveBlankPath(const char* iniPath, const char* path,
		char* resolvedPath, size_t resolvedPathSize)
	{
		resolvedPath[0] = '\0';
		if (path[0] == '\0')
			return;

		if (IsAbsoluteBlankPath(path)) {
			strncpy_s(resolvedPath, resolvedPathSize, path, _TRUNCATE);
			return;
		}

		char fullIniPath[MAX_PATH * 4] = {};
		char* fileName = NULL;
		DWORD pathLength = GetFullPathNameA(iniPath, sizeof(fullIniPath), fullIniPath, &fileName);
		if (pathLength == 0 || pathLength >= sizeof(fullIniPath) || fileName == NULL)
			return;

		*fileName = '\0';
		if (strlen(fullIniPath) + strlen(path) >= resolvedPathSize)
			return;

		strcpy_s(resolvedPath, resolvedPathSize, fullIniPath);
		strcat_s(resolvedPath, resolvedPathSize, path);
	}

	void ExpandBlankTextNewlines(char* value)
	{
		char* source = value;
		char* destination = value;
		while (*source != '\0') {
			if (source[0] == '\\' && source[1] == 'n') {
				*destination++ = '\n';
				source += 2;
			}
			else {
				*destination++ = *source++;
			}
		}
		*destination = '\0';
	}

	// Rejects instead of truncating, so the text never ends inside a UTF-8 sequence.
	// Paths in the log lines are capped: vnclog formats into 1024 chars and leaves a longer line unterminated.
	// False when the file is set but cannot be used; the text is then empty.
	bool ReadBlankTextFile(const char* iniPath, const char* rawPath, wchar_t* text, size_t textSize)
	{
		text[0] = L'\0';

		char path[MAX_PATH * 4] = {};
		ResolveBlankPath(iniPath, rawPath, path, sizeof(path));
		if (path[0] == '\0') {
			vnclog.Print(LL_INTERR, VNCLOG("cannot resolve BlankTextFile %.900s\n"), rawPath);
			return false;
		}

		HANDLE file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL,
			OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
		if (file == INVALID_HANDLE_VALUE) {
			vnclog.Print(LL_INTERR, VNCLOG("cannot open BlankTextFile %.900s (error %lu)\n"), path, GetLastError());
			return false;
		}

		char bytes[kBlankTextFileMaxBytes + 1];
		DWORD length = 0;
		BOOL readOk = ReadFile(file, bytes, sizeof(bytes), &length, NULL);
		DWORD readError = GetLastError();
		CloseHandle(file);
		if (!readOk) {
			vnclog.Print(LL_INTERR, VNCLOG("cannot read BlankTextFile %.900s (error %lu)\n"), path, readError);
			return false;
		}
		if (length > kBlankTextFileMaxBytes) {
			vnclog.Print(LL_INTERR, VNCLOG("BlankTextFile %.900s is larger than %lu bytes\n"), path, kBlankTextFileMaxBytes);
			return false;
		}
		if (memchr(bytes, 0, length) != NULL) {
			vnclog.Print(LL_INTERR, VNCLOG("BlankTextFile %.900s contains a zero byte\n"), path);
			return false;
		}

		const char* utf8 = bytes;
		if (length >= 3 && memcmp(utf8, "\xEF\xBB\xBF", 3) == 0) {
			utf8 += 3;
			length -= 3;
		}
		if (length == 0)
			return true;

		int count = MultiByteToWideChar(CP_UTF8, 0, utf8, static_cast<int>(length), text, static_cast<int>(textSize - 1));
		text[count] = L'\0';

		wchar_t* destination = text;
		for (const wchar_t* source = text; *source != L'\0'; source++) {
			if (*source != L'\r')
				*destination++ = *source;
		}
		if (destination != text && destination[-1] == L'\n')
			destination--;
		*destination = L'\0';
		return true;
	}

	// Saving text to such a BlankTextFile would replace the settings.
	bool IsIniFile(const char* iniPath, const char* rawPath)
	{
		char textPath[MAX_PATH * 4], fullText[MAX_PATH * 4], fullIni[MAX_PATH * 4];
		ResolveBlankPath(iniPath, rawPath, textPath, sizeof(textPath));
		return textPath[0] != '\0' &&
			GetFullPathNameA(textPath, sizeof(fullText), fullText, NULL) &&
			GetFullPathNameA(iniPath, sizeof(fullIni), fullIni, NULL) &&
			_stricmp(fullText, fullIni) == 0;
	}

	void FormatBlankColor(COLORREF color, char* value, size_t valueSize)
	{
		sprintf_s(value, valueSize, "%02X%02X%02X", GetRValue(color), GetGValue(color), GetBValue(color));
	}

	// Lines end in CRLF so the file reads well in Notepad; ReadBlankTextFile drops the CR
	// and one final line break, which the extra CRLF here gives back.
	// The text goes to a temporary file next to path, renamed by the caller.
	DWORD StageBlankTextFile(const char* path, const wchar_t* text, char* temporary)
	{
		std::wstring lines;
		for (const wchar_t* c = text; *c != L'\0'; c++) {
			if (*c == L'\n')
				lines += L'\r';
			lines += *c;
		}
		if (!lines.empty() && lines.back() == L'\n')
			lines += L"\r\n";
		std::string utf8;
		if (!lines.empty()) {
			int size = WideCharToMultiByte(CP_UTF8, 0, lines.data(), (int)lines.size(), NULL, 0, NULL, NULL);
			if (size == 0)
				return GetLastError();
			utf8.resize(size);
			WideCharToMultiByte(CP_UTF8, 0, lines.data(), (int)lines.size(), &utf8[0], size, NULL, NULL);
		}
		if (utf8.size() > kBlankTextFileMaxBytes)
			return ERROR_FILE_TOO_LARGE;

		char directory[MAX_PATH * 4];
		char* name = nullptr;
		DWORD length = GetFullPathNameA(path, sizeof(directory), directory, &name);
		if (!length)
			return GetLastError();
		if (length >= sizeof(directory) || !name)
			return ERROR_INVALID_NAME;
		*name = '\0';
		if (!GetTempFileNameA(directory, "nxv", 0, temporary))
			return GetLastError();
		HANDLE file = CreateFileA(temporary, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
		DWORD written = 0;
		bool ok = file != INVALID_HANDLE_VALUE &&
			WriteFile(file, utf8.data(), (DWORD)utf8.size(), &written, NULL) && written == utf8.size();
		DWORD error = ok ? ERROR_SUCCESS : GetLastError();
		if (file != INVALID_HANDLE_VALUE)
			CloseHandle(file);
		if (!ok)
			DeleteFileA(temporary);
		return ok ? ERROR_SUCCESS : (error ? error : ERROR_WRITE_FAULT);
	}
}

bool SettingsManager::isPasswdSet() const
{
    return !vncPasswdIsEmpty(m_pref_passwd);
}

bool SettingsManager::isPasswdViewOnlySet() const
{
    return !vncPasswdIsEmpty(m_pref_passwdViewOnly);
}

SettingsManager* SettingsManager::getInstance()
{
	if (!s_instance) {
		s_instance = new SettingsManager;
	}
	return s_instance;
}

SettingsManager::SettingsManager()
{
	setDefaults();
}

void SettingsManager::Initialize(char *configFile)
{
	iniFile.setIniFile(configFile);
	load();
}

void SettingsManager::setRunningFromExternalService(BOOL fEnabled)
{ 
	m_pref_fRunningFromExternalService = fEnabled; 
};

void SettingsManager::setDefaults()
{
	memset(reinterpret_cast<void*>(m_pref_accept_reject_mesg), 0, sizeof(m_pref_accept_reject_mesg));
	memset(reinterpret_cast<void*>(m_pref_passwd), 0, sizeof(m_pref_passwd));
	memset(reinterpret_cast<void*>(m_pref_passwdViewOnly), 0, sizeof(m_pref_passwdViewOnly));
	
	memset(reinterpret_cast<void*>(m_pref_authhosts), 0, sizeof(m_pref_authhosts));
	strcpy(m_pref_authhosts, "?");

	m_pref_keepAliveInterval = KEEPALIVE_INTERVAL;
	m_pref_IdleInputTimeout = 300;
	m_pref_Primary = true;
	m_pref_Secondary = false;
	m_pref_AutoPortSelect = FALSE;
	m_pref_PortNumber = RFB_PORT_OFFSET;
	m_pref_EnableConnection = TRUE;

	m_pref_QuerySetting = 2;
	m_pref_QueryTimeout = 10;
	m_pref_QueryDisableTime = 0;
	m_pref_QueryAccept = 0;
	m_pref_IdleTimeout = 0;
	m_pref_MaxViewerSetting = 0;
	m_pref_MaxViewers = 128;
	m_pref_EnableRemoteInputs = TRUE;
	m_pref_DisableLocalInputs = FALSE;
	m_pref_EnableJapInput = FALSE;
	m_pref_ForceCursorShape = FALSE;
	m_pref_EnableUnicodeInput = TRUE;
	m_pref_clearconsole = FALSE;
	m_pref_LockSettings = -1;
	m_pref_Collabo = false;
	m_pref_Frame = FALSE;
	m_pref_Notification = FALSE;
	m_pref_OSD = FALSE;
	m_pref_NotificationSelection = 0;
	m_pref_RemoveWallpaper = TRUE;
	m_pref_RemoveEffects = FALSE;
	m_pref_RemoveFontSmoothing = FALSE;
	m_pref_EnableBlankMonitor = TRUE;
	m_pref_BlankInputsOnly = FALSE;
	m_pref_BlankOnConnect = TRUE;
	m_pref_BlankLogo[0] = '\0';
	m_pref_BlankLogoSetting[0] = '\0';
	m_pref_BlankTextFileSetting[0] = '\0';
	m_pref_BlankText[0] = L'\0';
	m_pref_BlankTextFileSet = false;
	m_pref_BlankTextUnreadable = false;
	m_pref_BlankBackground = kDefaultBlankBackground;
	m_pref_BlankTextColor = kDefaultBlankTextColor;
	strcpy_s(m_pref_BlankFont, "Segoe UI");
	m_pref_BlankFontSize = 0;
	m_pref_QueryIfNoLogon = 1;
	m_pref_DefaultScale = 1;
	m_pref_Secure = false;

	m_pref_Rdpmode = 0;
	m_pref_Noscreensaver = 0;
	m_pref_LoopbackOnly = true;
	m_pref_AllowLoopback = true;
	m_pref_AuthRequired = false;
	m_pref_ConnectPriority = 0;

	m_pref_DebugMode = 0;
	memset(reinterpret_cast<void*>(m_pref_DebugPath), 0, sizeof(m_pref_DebugPath));
	m_pref_DebugLevel = 0;
	G_SENDBUFFER_EX = 8192;

	m_pref_fEnableStateUpdates = false;
	m_pref_fEnableKeepAlive = false;
	m_pref_fRunningFromExternalService = false;
	m_pref_fRunningFromExternalServiceRdp = false;
	m_pref_fAutoRestart = false;

	m_pref_MaxCpu = 100;
	m_pref_MaxFPS = 25;
	m_pref_ipv6_allowed = false;

	memset(m_pref_alternateShell, 0, 129);
	strcpy_s(m_pref_language, "en");  // Default to English

};

void SettingsManager::load()
{
	m_pref_RemoveWallpaper = iniFile.ReadInt("admin", "RemoveWallpaper", m_pref_RemoveWallpaper);
	m_pref_RemoveEffects = iniFile.ReadInt("admin", "RemoveEffects", m_pref_RemoveEffects);
	m_pref_RemoveFontSmoothing = iniFile.ReadInt("admin", "RemoveFontSmoothing", m_pref_RemoveFontSmoothing);
	m_pref_Rdpmode = iniFile.ReadInt("admin", "rdpmode", m_pref_Rdpmode);
	m_pref_Noscreensaver = iniFile.ReadInt("admin", "noscreensaver", m_pref_Noscreensaver);
	m_pref_Secure = iniFile.ReadInt("admin", "Secure", m_pref_Secure);
	m_pref_ipv6_allowed = iniFile.ReadInt("admin", "UseIpv6", m_pref_ipv6_allowed);
	m_pref_AllowLoopback = iniFile.ReadInt("admin", "AllowLoopback", m_pref_AllowLoopback);
	setLoopbackOnly(iniFile.ReadInt("admin", "LoopbackOnly", m_pref_LoopbackOnly));
	m_pref_AuthRequired = iniFile.ReadInt("admin", "AuthRequired", m_pref_AuthRequired);
	m_pref_ConnectPriority = iniFile.ReadInt("admin", "ConnectPriority", m_pref_ConnectPriority);
	iniFile.ReadString("admin", "AuthHosts", m_pref_authhosts, sizeof(m_pref_authhosts));
	m_pref_keepAliveInterval = iniFile.ReadInt("admin", "KeepAliveInterval", m_pref_keepAliveInterval);
	m_pref_IdleInputTimeout = iniFile.ReadInt("admin", "IdleInputTimeout", m_pref_IdleInputTimeout);
	iniFile.ReadString("admin", "accept_reject_mesg", m_pref_accept_reject_mesg, 512);
	m_pref_DebugMode = iniFile.ReadInt("admin", "DebugMode", m_pref_DebugMode);
	iniFile.ReadString("admin", "path", m_pref_DebugPath, 512);
	m_pref_DebugLevel = iniFile.ReadInt("admin", "DebugLevel", m_pref_DebugLevel);
	m_pref_EnableBlankMonitor = iniFile.ReadInt("admin", "BlankMonitorEnabled", m_pref_EnableBlankMonitor);
	m_pref_BlankOnConnect = iniFile.ReadInt("admin", "BlankOnConnect", m_pref_BlankOnConnect);
	char blankLogo[sizeof(m_pref_BlankLogo)] = {};
	iniFile.ReadString("admin", "BlankLogo", blankLogo, sizeof(blankLogo));
	char resolvedBlankLogo[sizeof(m_pref_BlankLogo)] = {};
	ResolveBlankPath(iniFile.strIniFile, blankLogo, resolvedBlankLogo, sizeof(resolvedBlankLogo));

	char blankTextFile[MAX_PATH * 4] = {};
	iniFile.ReadString("admin", "BlankTextFile", blankTextFile, sizeof(blankTextFile));
	const bool blankTextFileSet = blankTextFile[0] != '\0';
	wchar_t blankText[kBlankTextCapacity] = {};
	if (blankTextFileSet) {
		m_pref_BlankTextUnreadable = !ReadBlankTextFile(iniFile.strIniFile, blankTextFile, blankText, _countof(blankText)) ||
			IsIniFile(iniFile.strIniFile, blankTextFile);
	}
	else {
		char legacyBlankText[4096] = {};
		iniFile.ReadString("admin", "BlankText", legacyBlankText, sizeof(legacyBlankText));
		ExpandBlankTextNewlines(legacyBlankText);
		size_t legacyLength = strlen(legacyBlankText);
		// A lone \n keeps the layout on, as it did before the final \n was stripped.
		if (legacyLength > 1 && legacyBlankText[legacyLength - 1] == '\n')
			legacyBlankText[legacyLength - 1] = '\0';
		MultiByteToWideChar(CP_ACP, 0, legacyBlankText, -1, blankText, _countof(blankText));
	}

	strcpy_s(m_pref_BlankLogo, resolvedBlankLogo);
	strcpy_s(m_pref_BlankLogoSetting, blankLogo);
	strcpy_s(m_pref_BlankTextFileSetting, blankTextFile);
	wcscpy_s(m_pref_BlankText, blankText);
	m_pref_BlankTextFileSet = blankTextFileSet;
	if (!blankTextFileSet)
		m_pref_BlankTextUnreadable = false;

	char blankBackground[16] = {};
	iniFile.ReadString("admin", "BlankBackground", blankBackground, sizeof(blankBackground));
	m_pref_BlankBackground = ParseBlankColor(blankBackground, kDefaultBlankBackground);

	char blankTextColor[16] = {};
	iniFile.ReadString("admin", "BlankTextColor", blankTextColor, sizeof(blankTextColor));
	m_pref_BlankTextColor = ParseBlankColor(blankTextColor, kDefaultBlankTextColor);

	char blankFont[sizeof(m_pref_BlankFont)] = {};
	iniFile.ReadString("admin", "BlankFont", blankFont, sizeof(blankFont));
	strcpy_s(m_pref_BlankFont, blankFont[0] == '\0' ? "Segoe UI" : blankFont);
	m_pref_BlankFontSize = iniFile.ReadInt("admin", "BlankFontSize", 0);
	m_pref_BlankInputsOnly = iniFile.ReadInt("admin", "BlankInputsOnly", m_pref_BlankInputsOnly); //PGM
	m_pref_DefaultScale = iniFile.ReadInt("admin", "DefaultScale", m_pref_DefaultScale);
	m_pref_Primary = iniFile.ReadInt("admin", "primary", m_pref_Primary);
	m_pref_Secondary = iniFile.ReadInt("admin", "secondary", m_pref_Secondary);
	m_pref_EnableConnection = iniFile.ReadInt("admin", "SocketConnect", m_pref_EnableConnection);
	m_pref_AutoPortSelect = iniFile.ReadInt("admin", "AutoPortSelect", m_pref_AutoPortSelect);
	m_pref_PortNumber = iniFile.ReadInt("admin", "PortNumber", m_pref_PortNumber);
	m_pref_IdleTimeout = iniFile.ReadInt("admin", "IdleTimeout", m_pref_IdleTimeout);
	m_pref_QuerySetting = iniFile.ReadInt("admin", "QuerySetting", m_pref_QuerySetting);
	m_pref_QueryTimeout = iniFile.ReadInt("admin", "QueryTimeout", m_pref_QueryTimeout);
	m_pref_QueryDisableTime = iniFile.ReadInt("admin", "QueryDisableTime", m_pref_QueryDisableTime);
	m_pref_QueryAccept = iniFile.ReadInt("admin", "QueryAccept", m_pref_QueryAccept);
	m_pref_MaxViewerSetting = iniFile.ReadInt("admin", "MaxViewerSetting", m_pref_MaxViewerSetting);
	m_pref_MaxViewers = iniFile.ReadInt("admin", "MaxViewers", m_pref_MaxViewers);
	m_pref_Collabo = iniFile.ReadInt("admin", "Collabo", m_pref_Collabo);
	m_pref_Frame = iniFile.ReadInt("admin", "Frame", m_pref_Frame);
	m_pref_Notification = iniFile.ReadInt("admin", "Notification", m_pref_Notification);
	m_pref_OSD = iniFile.ReadInt("admin", "OSD", m_pref_OSD);
	m_pref_NotificationSelection = iniFile.ReadInt("admin", "NotificationSelection", m_pref_NotificationSelection);
	m_pref_QueryIfNoLogon = iniFile.ReadInt("admin", "QueryIfNoLogon", m_pref_QueryIfNoLogon);
	if (!iniFile.ReadPassword(m_pref_passwd, MAXPWLEN))
		clearPasswd();
	if (!iniFile.ReadPasswordViewOnly(m_pref_passwdViewOnly, MAXPWLEN))
		clearPasswdViewOnly();
	m_pref_EnableRemoteInputs = iniFile.ReadInt("admin", "InputsEnabled", m_pref_EnableRemoteInputs);
	m_pref_LockSettings = iniFile.ReadInt("admin", "LockSetting", m_pref_LockSettings);
	m_pref_DisableLocalInputs = iniFile.ReadInt("admin", "LocalInputsDisabled", m_pref_DisableLocalInputs);
	m_pref_EnableJapInput = iniFile.ReadInt("admin", "EnableJapInput", m_pref_EnableJapInput);
	m_pref_ForceCursorShape = iniFile.ReadInt("admin", "ForceCursorShape", m_pref_ForceCursorShape);
	m_pref_EnableUnicodeInput = iniFile.ReadInt("admin", "EnableUnicodeInput", m_pref_EnableUnicodeInput);
	// Safety check: Both JapInput and UnicodeInput enabled simultaneously causes "End of stream" bug
	// If both are enabled, disable UnicodeInput (JapInput takes precedence when both are set)
	if (m_pref_EnableJapInput && m_pref_EnableUnicodeInput) {
		m_pref_EnableUnicodeInput = FALSE;
	}
	m_pref_clearconsole = iniFile.ReadInt("admin", "clearconsole", m_pref_clearconsole);
	G_SENDBUFFER_EX = iniFile.ReadInt("admin", "sendbuffer", G_SENDBUFFER_EX);	

	iniFile.ReadString("admin", "alternate_shell", m_pref_alternateShell, 1024);

	m_pref_MaxCpu = iniFile.ReadInt("poll", "MaxCpu2", m_pref_MaxCpu);
	if (m_pref_MaxCpu == 0)
		m_pref_MaxCpu = 100;
	setMaxFPS(iniFile.ReadInt("poll", "MaxFPS", m_pref_MaxFPS));
	
	// Language setting
	iniFile.ReadString("admin", "Language", m_pref_language, 16);
}

DWORD SettingsManager::save(Changes changes, bool& iniSaved)
{
	iniSaved = false;
	char path[MAX_PATH];
	char* name = nullptr;
	DWORD length = GetFullPathNameA(iniFile.strIniFile, MAX_PATH, path, &name);
	if (!length)
		return GetLastError();
	if (length >= MAX_PATH || !name)
		return ERROR_INVALID_NAME;

	DWORD attributes = GetFileAttributesA(path);
	bool exists = attributes != INVALID_FILE_ATTRIBUTES;
	if (!exists) {
		DWORD error = GetLastError();
		if (error != ERROR_FILE_NOT_FOUND)
			return error;
	} else if (attributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_READONLY)) {
		return ERROR_ACCESS_DENIED;
	}

	// The file on disk decides which text file is in use: another settings window may have set it.
	IniFile disk;
	disk.setIniFile(path);
	char textFile[MAX_PATH * 4] = "";
	disk.ReadString("admin", "BlankTextFile", textFile, sizeof(textFile));
	const bool textFileActive = textFile[0] != '\0';
	if (!textFileActive)
		strcpy_s(textFile, "blank.txt");
	char textPath[MAX_PATH * 4] = "";
	char textTemporary[MAX_PATH] = "";
	if (changes.blankText) {
		ResolveBlankPath(iniFile.strIniFile, textFile, textPath, sizeof(textPath));
		if (textPath[0] == '\0' || IsIniFile(path, textFile))
			return ERROR_INVALID_NAME;
		DWORD error = StageBlankTextFile(textPath, m_pref_BlankText, textTemporary);
		if (error != ERROR_SUCCESS)
			return error;
	}

	// Start with a snapshot of the current file so unknown and INI-only
	// settings survive. GetTempFileName creates an empty file for first use.
	char directory[MAX_PATH];
	strcpy_s(directory, path);
	directory[name - path] = '\0';
	char temporary[MAX_PATH];
	if (!GetTempFileNameA(directory, "nxv", 0, temporary)) {
		DWORD error = GetLastError();
		if (textTemporary[0])
			DeleteFileA(textTemporary);
		return error;
	}

	IniFile target;
	target.setIniFile(temporary);
	bool ok = (!exists || CopyFileA(path, temporary, FALSE)) && writeSettings(target, changes, textFile);
	// A text file the INI does not use yet is published first, so a failed INI rename changes nothing the
	// server reads. A file in use goes after the INI: its new text must not go live with the old settings.
	const bool textFirst = textTemporary[0] && !textFileActive;
	if (ok && textFirst)
		ok = MoveFileExA(textTemporary, textPath, MOVEFILE_REPLACE_EXISTING) != FALSE;
	if (ok)
		ok = MoveFileExA(temporary, path, MOVEFILE_REPLACE_EXISTING) != FALSE;
	if (!ok) {
		DWORD error = GetLastError();
		DeleteFileA(temporary);
		if (textTemporary[0])
			DeleteFileA(textTemporary);
		return error ? error : ERROR_WRITE_FAULT;
	}
	iniSaved = true;
	if (!textTemporary[0])
		return ERROR_SUCCESS;

	if (!textFirst && !MoveFileExA(textTemporary, textPath, MOVEFILE_REPLACE_EXISTING)) {
		DWORD error = GetLastError();
		DeleteFileA(textTemporary);
		return error;
	}
	strcpy_s(m_pref_BlankTextFileSetting, textFile);
	m_pref_BlankTextFileSet = true;
	m_pref_BlankTextUnreadable = false;
	return ERROR_SUCCESS;
}

bool SettingsManager::writeSettings(IniFile& target, Changes changes, char* blankTextFile)
{
	if (changes.password) {
		bool ok = isPasswdSet() ? target.WritePassword(m_pref_passwd) : target.ClearPassword();
		if (!ok)
			return false;
	}
	if (changes.viewOnlyPassword) {
		bool ok = isPasswdViewOnlySet() ? target.WritePasswordViewOnly(m_pref_passwdViewOnly) : target.ClearPasswordViewOnly();
		if (!ok)
			return false;
	}
	if (changes.authHosts && !target.WriteString("admin", "AuthHosts", m_pref_authhosts))
		return false;
	// Only with new text: another settings window may have set the key since this one loaded.
	if (changes.blankText && !target.WriteString("admin", "BlankTextFile", blankTextFile))
		return false;

	char blankBackground[8], blankTextColor[8];
	FormatBlankColor(m_pref_BlankBackground, blankBackground, sizeof(blankBackground));
	FormatBlankColor(m_pref_BlankTextColor, blankTextColor, sizeof(blankTextColor));

	// Short-circuit on the first write error. Values with no dialog control
	// (such as FileTransferRoot and the legacy BlankText) stay in the copy.
	return target.WriteInt("admin", "BlankOnConnect", m_pref_BlankOnConnect) &&
		target.WriteString("admin", "BlankLogo", m_pref_BlankLogoSetting) &&
		target.WriteString("admin", "BlankBackground", blankBackground) &&
		target.WriteString("admin", "BlankTextColor", blankTextColor) &&
		target.WriteString("admin", "BlankFont", m_pref_BlankFont) &&
		target.WriteInt("admin", "BlankFontSize", m_pref_BlankFontSize) &&
		target.WriteInt("admin", "BlankMonitorEnabled", m_pref_EnableBlankMonitor) &&
		target.WriteInt("admin", "BlankInputsOnly", m_pref_BlankInputsOnly) &&
		target.WriteInt("admin", "DefaultScale", m_pref_DefaultScale) &&
		target.WriteInt("admin", "primary", m_pref_Primary) &&
		target.WriteInt("admin", "secondary", m_pref_Secondary) &&
		target.WriteInt("admin", "SocketConnect", m_pref_EnableConnection) &&
		target.WriteInt("admin", "AutoPortSelect", m_pref_AutoPortSelect) &&
		(m_pref_AutoPortSelect || target.WriteInt("admin", "PortNumber", m_pref_PortNumber)) &&
		target.WriteInt("admin", "InputsEnabled", m_pref_EnableRemoteInputs) &&
		target.WriteInt("admin", "LocalInputsDisabled", m_pref_DisableLocalInputs) &&
		target.WriteInt("admin", "IdleTimeout", m_pref_IdleTimeout) &&
		target.WriteInt("admin", "EnableJapInput", m_pref_EnableJapInput) &&
		target.WriteInt("admin", "ForceCursorShape", m_pref_ForceCursorShape) &&
		target.WriteInt("admin", "EnableUnicodeInput", m_pref_EnableUnicodeInput) &&
		target.WriteInt("admin", "QuerySetting", m_pref_QuerySetting) &&
		target.WriteInt("admin", "QueryTimeout", m_pref_QueryTimeout) &&
		target.WriteInt("admin", "QueryDisableTime", m_pref_QueryDisableTime) &&
		target.WriteInt("admin", "QueryAccept", m_pref_QueryAccept) &&
		target.WriteInt("admin", "MaxViewerSetting", m_pref_MaxViewerSetting) &&
		target.WriteInt("admin", "MaxViewers", m_pref_MaxViewers) &&
		target.WriteInt("admin", "Collabo", m_pref_Collabo) &&
		target.WriteInt("admin", "Frame", m_pref_Frame) &&
		target.WriteInt("admin", "OSD", m_pref_OSD) &&
		target.WriteInt("admin", "QueryIfNoLogon", m_pref_QueryIfNoLogon) &&
		target.WriteInt("admin", "LockSetting", m_pref_LockSettings) &&
		target.WriteInt("admin", "RemoveWallpaper", m_pref_RemoveWallpaper) &&
		target.WriteInt("admin", "DebugMode", m_pref_DebugMode) &&
		target.WriteString("admin", "path", m_pref_DebugPath) &&
		target.WriteInt("admin", "DebugLevel", m_pref_DebugLevel) &&
		target.WriteInt("admin", "AllowLoopback", m_pref_AllowLoopback) &&
		target.WriteInt("admin", "UseIpv6", m_pref_ipv6_allowed) &&
		target.WriteInt("admin", "LoopbackOnly", m_pref_LoopbackOnly) &&
		target.WriteInt("admin", "KeepAliveInterval", m_pref_keepAliveInterval) &&
		target.WriteInt("admin", "IdleInputTimeout", m_pref_IdleInputTimeout) &&
		target.WriteInt("admin", "rdpmode", m_pref_Rdpmode) &&
		target.WriteInt("admin", "noscreensaver", m_pref_Noscreensaver) &&
		target.WriteInt("admin", "Secure", m_pref_Secure) &&
		target.WriteInt("admin", "ConnectPriority", m_pref_ConnectPriority) &&
		target.WriteInt("admin", "AuthRequired", m_pref_AuthRequired) &&
		target.WriteString("admin", "accept_reject_mesg", m_pref_accept_reject_mesg) &&
		target.WriteInt("poll", "MaxCpu2", m_pref_MaxCpu) &&
		target.WriteInt("poll", "MaxFPS", m_pref_MaxFPS) &&
		target.WriteString("admin", "Language", m_pref_language);
}

void SettingsManager::setkeepAliveInterval(int secs) {
	m_pref_keepAliveInterval = secs;
}

void SettingsManager::setIdleTimeout(int secs) {
	m_pref_IdleTimeout = secs;
}

void SettingsManager::setIdleInputTimeout(int secs) {
	m_pref_IdleInputTimeout= secs;
}
