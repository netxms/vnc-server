// This file is part of UltraVNC
// https://github.com/ultravnc/UltraVNC
// https://uvnc.com/
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// SPDX-FileCopyrightText: Copyright (C) 2002-2025 UltraVNC Team Members. All Rights Reserved.
// SPDX-FileCopyrightText: Copyright (C) 1999-2002 Vdacc-VNC & eSVNC Projects. All Rights Reserved.
//


// For translating all messages
// find and translate all MessageBox                          -- done
// find and translate all MsgBox                              -- done
// find and translate all sendMessage with strings            -- done
// find and copy here and delete all messages string const    -- done
// find and translate all SetWindowText                       -- done
// find and translate all SetDlgItemText                      -- done

// All VNCLOG messages are NOT translated for now


#ifdef LOCALIZATION_MESSAGES

// LOCALIZATION_MESSAGES is only declare in winvnc.cpp

char sz_ID_FAILED_INIT[64];  //    "Failed to initialise the socket system"
char sz_ID_WINVNC_USAGE[64];  //   "NetXMS VNC Server Usage"
char sz_ID_ANOTHER_INST[64];  //   "Another instance of NetXMS VNC Server is already running"
char sz_ID_NO_EXIST_INST[64];  // "No existing instance of NetXMS VNC Server could be contacted"
char sz_ID_UNABLE_INST[64];  //    "Unable to install NetXMS VNC Server service"
char sz_ID_SCM_NOT_HERE[128];  // "The SCM could not be contacted - the NetXMS VNC Server service was not installed"
char sz_ID_SERV_NOT_REG[64];   // "The NetXMS VNC Server service could not be registered"
char sz_ID_SERV_FAIL_ST[64];  //   "The NetXMS VNC Server service failed to start"
char sz_ID_SERV_CT_MISS[128];  // "The Service Control Manager could not be contacted - the NetXMS VNC Server service was not registered"
char sz_ID_SERV_OLD_REG[64];  //   "The NetXMS VNC Server service is already registered"
char sz_ID_SERVHELP_UNAB[128]; // "WARNING:Unable to install the ServiceHelper hook\nGlobal user-specific registry settings will not be loaded"
char sz_ID_SERV_CT_UNREG[128]; // "The Service Control Manager could not be contacted - the NetXMS VNC Server service was not unregistered"
char sz_ID_SERV_NOT_UNRG[64];  //  "The NetXMS VNC Server service could not be unregistered"
char sz_ID_SERV_NCONTACT[64];  //  "The NetXMS VNC Server service could not be contacted"
char sz_ID_SERVHELP_NREM[126]; // "WARNING:The ServiceHelper hook entry could not be removed from the registry"
char sz_ID_SERV_NOT_STOP[64];  //  "The NetXMS VNC Server service could not be stopped"
char sz_ID_SERV_MK_UNREG[128];  // "The NetXMS VNC Server service is already marked to be unregistered"
char sz_ID_SERV_NT_FOUND[64];
char sz_ID_WINVNC_ERROR[64];
char sz_ID_WINVNC_WARNIN[64];  //  "NetXMS VNC Server - Warning"
char sz_ID_NO_PASSWD_NO_OVERRIDE_ERR[200];
char sz_ID_NO_PASSWD_NO_OVERRIDE_WARN[160];
char sz_ID_NO_PASSWD_NO_LOGON_WARN [192]; // "WARNING : This machine has no default password set. NetXMS VNC Server will present the Default Properties dialog now to allow one to be entered.";
char sz_ID_NO_OVERRIDE_ERR [200];
char sz_ID_NO_CURRENT_USER_ERR [128]; // = "The NetXMS VNC Server settings for the current user are unavailable at present.";
char sz_ID_CANNOT_EDIT_DEFAULT_PREFS [128]; // = "You do not have sufficient priviliges to edit the default local NetXMS VNC Server settings.";
char sz_ID_NO_PASSWORD_WARN [200]; 
char sz_ID_MB1 [10]; //  "MB1";
char sz_ID_WVNC [10]; //  "WVNC";
char sz_ID_WARNING [64] ; //  "WARNING";
char sz_ID_DESKTOP_BITBLT_ROOT [128]; //   "vncDesktop : root device doesn't support BitBlt\n"       "NetXMS VNC Server cannot be used with this graphics device driver";
char sz_ID_DESKTOP_BITBLT_MEM [128];  //   "vncDesktop : memory device doesn't support GetDIBits\n"  "NetXMS VNC Server cannot be used with this graphics device driver";
char sz_ID_DESKTOP_PLANAR_NOTC [128]; //   "vncDesktop : current display is PLANAR, not CHUNKY!\n"   "NetXMS VNC Server cannot be used with this graphics device driver";
char sz_ID_SERV_SUCCESS_INST[200];
char sz_ID_SERV_SUCCESS_REG[200];
char sz_ID_SERV_SUCCESS_UNREG[64]; //    "The NetXMS VNC Server service has been unregistered";
char sz_ID_ULTRAVNC_WARNING [64]; //     "NetXMS VNC Server - Warning";

char sz_ID_CURRENT_USER_PROP [64]; //   "NetXMS VNC Server: Current User Properties"
char sz_ID_DEFAULT_SYST_PROP [64]; //  "NetXMS VNC Server: Default Local System Properties"
char sz_ID_AUTOREJECT_U [64] ; //  "AutoReject:%u"
char sz_ID_AUTOACCEPT_U [64] ; //  "AutoAccept:%u"
char sz_ID_CADERROR [128];
char sz_ID_CADERRORFILE [128];
char sz_ID_CADPERMISSION [128];

// New string definitions for hardcoded MessageBoxSecure strings
char sz_ID_WINDOWS_XP_SPECIAL_BUILD[64];
char sz_ID_WARNING_CAPTION[64];
char sz_ID_ERROR_OS_NOT_SUPPORTED[64];
char sz_ID_UNSUPPORTED_OS_CAPTION[64];
char sz_ID_KILL_VIEWERS_QUESTION[128];
char sz_ID_RESTART_SERVER_QUESTION[128];
char sz_ID_CLOSE_SERVER_QUESTION[128];
char sz_ID_REBOOT_SYSTEM_QUESTION[128];
char sz_ID_FORCE_REBOOT_QUESTION[128];
char sz_ID_UNINSTALL_SERVICE_QUESTION[128];
char sz_ID_INSTALL_SERVICE_QUESTION[128];
char sz_ID_STOP_SERVICE_QUESTION[128];
char sz_ID_START_SERVICE_QUESTION[128];
char sz_ID_SYSTEM_CAPTION[64];
char sz_ID_SERVICE_CAPTION[64];
char sz_ID_FAILED_OPEN_SVC_MGR[128];
char sz_ID_FAILED_PERMISSION_DENIED[128];
char sz_ID_FAILED_CREATE_SVC[128];
char sz_ID_FAILED_SVC_NOT_INSTALLED[128];
char sz_ID_FAILED_OPEN_SVC[128];
char sz_ID_FAILED_QUERY_SVC_STATUS[128];
char sz_ID_FAILED_DELETE_SVC[128];
char sz_ID_WRONG_PASSWORD_RETRY[128];
char sz_ID_ERROR_CAPTION[64];
char sz_ID_UAC_DISABLED_REGISTRY[128];
char sz_ID_VERIFY_SAME_FOLDER[256];

// Driver message string definitions


int Load_Localization(HINSTANCE hInstance) 
{

   LoadString(hInstance, ID_FAILED_INIT, sz_ID_FAILED_INIT, _countof(sz_ID_FAILED_INIT)); 
   LoadString(hInstance, ID_WINVNC_USAGE, sz_ID_WINVNC_USAGE, _countof(sz_ID_WINVNC_USAGE)); 
   LoadString(hInstance, ID_ANOTHER_INST, sz_ID_ANOTHER_INST, _countof(sz_ID_ANOTHER_INST)); 
   LoadString(hInstance, ID_NO_EXIST_INST, sz_ID_NO_EXIST_INST, _countof(sz_ID_NO_EXIST_INST));
   LoadString(hInstance, ID_UNABLE_INST, sz_ID_UNABLE_INST, _countof(sz_ID_UNABLE_INST)); 
   LoadString(hInstance, ID_SCM_NOT_HERE, sz_ID_SCM_NOT_HERE, _countof(sz_ID_SCM_NOT_HERE)); 
   LoadString(hInstance, ID_SERV_NOT_REG, sz_ID_SERV_NOT_REG, _countof(sz_ID_SERV_NOT_REG)); 
   LoadString(hInstance, ID_SERV_FAIL_ST, sz_ID_SERV_FAIL_ST, _countof(sz_ID_SERV_FAIL_ST)); 
   LoadString(hInstance, ID_SERV_CT_MISS, sz_ID_SERV_CT_MISS, _countof(sz_ID_SERV_CT_MISS)); 
   LoadString(hInstance, ID_SERV_OLD_REG, sz_ID_SERV_OLD_REG, _countof(sz_ID_SERV_OLD_REG)); 
   LoadString(hInstance, ID_SERVHELP_UNAB, sz_ID_SERVHELP_UNAB, _countof(sz_ID_SERVHELP_UNAB)); 
   LoadString(hInstance, ID_SERV_CT_UNREG, sz_ID_SERV_CT_UNREG, _countof(sz_ID_SERV_CT_UNREG)); 
   LoadString(hInstance, ID_SERV_NOT_UNRG, sz_ID_SERV_NOT_UNRG, _countof(sz_ID_SERV_NOT_UNRG));  
   LoadString(hInstance, ID_SERV_NCONTACT, sz_ID_SERV_NCONTACT, _countof(sz_ID_SERV_NCONTACT)); 
   LoadString(hInstance, ID_SERVHELP_NREM, sz_ID_SERVHELP_NREM, _countof(sz_ID_SERVHELP_NREM)); 
   LoadString(hInstance, ID_SERV_NOT_STOP, sz_ID_SERV_NOT_STOP, _countof(sz_ID_SERV_NOT_STOP));  
   LoadString(hInstance, ID_SERV_MK_UNREG, sz_ID_SERV_MK_UNREG, _countof(sz_ID_SERV_MK_UNREG)); 
   LoadString(hInstance, ID_SERV_NT_FOUND, sz_ID_SERV_NT_FOUND, _countof(sz_ID_SERV_NT_FOUND));
   LoadString(hInstance, ID_WINVNC_ERROR, sz_ID_WINVNC_ERROR, _countof(sz_ID_WINVNC_ERROR));
   LoadString(hInstance, ID_WINVNC_WARNIN, sz_ID_WINVNC_WARNIN, _countof(sz_ID_WINVNC_WARNIN)); 
   LoadString(hInstance, ID_NO_PASSWD_NO_OVERRIDE_ERR, sz_ID_NO_PASSWD_NO_OVERRIDE_ERR, _countof(sz_ID_NO_PASSWD_NO_OVERRIDE_ERR));
   LoadString(hInstance, ID_NO_PASSWD_NO_OVERRIDE_WARN, sz_ID_NO_PASSWD_NO_OVERRIDE_WARN, _countof(sz_ID_NO_PASSWD_NO_OVERRIDE_WARN));
   LoadString(hInstance, ID_NO_PASSWD_NO_LOGON_WARN, sz_ID_NO_PASSWD_NO_LOGON_WARN, _countof(sz_ID_NO_PASSWD_NO_LOGON_WARN)); 
   LoadString(hInstance, ID_NO_OVERRIDE_ERR, sz_ID_NO_OVERRIDE_ERR, _countof(sz_ID_NO_OVERRIDE_ERR));
   LoadString(hInstance, ID_NO_CURRENT_USER_ERR, sz_ID_NO_CURRENT_USER_ERR, _countof(sz_ID_NO_CURRENT_USER_ERR));
   LoadString(hInstance, ID_CANNOT_EDIT_DEFAULT_PREFS, sz_ID_CANNOT_EDIT_DEFAULT_PREFS, _countof(sz_ID_CANNOT_EDIT_DEFAULT_PREFS)); 
   LoadString(hInstance, ID_NO_PASSWORD_WARN, sz_ID_NO_PASSWORD_WARN, _countof(sz_ID_NO_PASSWORD_WARN)); 
   LoadString(hInstance, ID_MB1, sz_ID_MB1, _countof(sz_ID_MB1)); 
   LoadString(hInstance, ID_WVNC, sz_ID_WVNC, _countof(sz_ID_WVNC)); 
   LoadString(hInstance, ID_WARNING, sz_ID_WARNING, _countof(sz_ID_WARNING)); 
   LoadString(hInstance, ID_DESKTOP_BITBLT_ROOT, sz_ID_DESKTOP_BITBLT_ROOT, _countof(sz_ID_DESKTOP_BITBLT_ROOT));
   LoadString(hInstance, ID_DESKTOP_BITBLT_MEM, sz_ID_DESKTOP_BITBLT_MEM, _countof(sz_ID_DESKTOP_BITBLT_MEM));
   LoadString(hInstance, ID_DESKTOP_PLANAR_NOTC, sz_ID_DESKTOP_PLANAR_NOTC, _countof(sz_ID_DESKTOP_PLANAR_NOTC)); 
   LoadString(hInstance, ID_SERV_SUCCESS_INST, sz_ID_SERV_SUCCESS_INST, _countof(sz_ID_SERV_SUCCESS_INST));
   LoadString(hInstance, ID_SERV_SUCCESS_REG, sz_ID_SERV_SUCCESS_REG, _countof(sz_ID_SERV_SUCCESS_REG));
   LoadString(hInstance, ID_SERV_SUCCESS_UNREG, sz_ID_SERV_SUCCESS_UNREG, _countof(sz_ID_SERV_SUCCESS_UNREG)); 
   LoadString(hInstance, ID_ULTRAVNC_WARNING, sz_ID_ULTRAVNC_WARNING, _countof(sz_ID_ULTRAVNC_WARNING)); 
   LoadString(hInstance, ID_CURRENT_USER_PROP, sz_ID_CURRENT_USER_PROP, _countof(sz_ID_CURRENT_USER_PROP)); 
   LoadString(hInstance, ID_DEFAULT_SYST_PROP, sz_ID_DEFAULT_SYST_PROP, _countof(sz_ID_DEFAULT_SYST_PROP)); 
   LoadString(hInstance, ID_AUTOREJECT_U, sz_ID_AUTOREJECT_U, _countof(sz_ID_AUTOREJECT_U));
   LoadString(hInstance, ID_AUTOACCEPT_U, sz_ID_AUTOACCEPT_U, _countof(sz_ID_AUTOACCEPT_U));
   LoadString(hInstance, ID_CADERROR, sz_ID_CADERROR, _countof(sz_ID_CADERROR));
   LoadString(hInstance, ID_CADERROR, sz_ID_CADERRORFILE, _countof(sz_ID_CADERRORFILE));
   LoadString(hInstance, ID_CADERROR, sz_ID_CADPERMISSION, _countof(sz_ID_CADPERMISSION));

   // LoadString calls for new hardcoded strings
   LoadString(hInstance, IDS_WINDOWS_XP_SPECIAL_BUILD, sz_ID_WINDOWS_XP_SPECIAL_BUILD, _countof(sz_ID_WINDOWS_XP_SPECIAL_BUILD));
   LoadString(hInstance, IDS_WARNING_CAPTION, sz_ID_WARNING_CAPTION, _countof(sz_ID_WARNING_CAPTION));
   LoadString(hInstance, IDS_ERROR_OS_NOT_SUPPORTED, sz_ID_ERROR_OS_NOT_SUPPORTED, _countof(sz_ID_ERROR_OS_NOT_SUPPORTED));
   LoadString(hInstance, IDS_UNSUPPORTED_OS_CAPTION, sz_ID_UNSUPPORTED_OS_CAPTION, _countof(sz_ID_UNSUPPORTED_OS_CAPTION));
   LoadString(hInstance, IDS_KILL_VIEWERS_QUESTION, sz_ID_KILL_VIEWERS_QUESTION, _countof(sz_ID_KILL_VIEWERS_QUESTION));
   LoadString(hInstance, IDS_RESTART_SERVER_QUESTION, sz_ID_RESTART_SERVER_QUESTION, _countof(sz_ID_RESTART_SERVER_QUESTION));
   LoadString(hInstance, IDS_CLOSE_SERVER_QUESTION, sz_ID_CLOSE_SERVER_QUESTION, _countof(sz_ID_CLOSE_SERVER_QUESTION));
   LoadString(hInstance, IDS_REBOOT_SYSTEM_QUESTION, sz_ID_REBOOT_SYSTEM_QUESTION, _countof(sz_ID_REBOOT_SYSTEM_QUESTION));
   LoadString(hInstance, IDS_FORCE_REBOOT_QUESTION, sz_ID_FORCE_REBOOT_QUESTION, _countof(sz_ID_FORCE_REBOOT_QUESTION));
   LoadString(hInstance, IDS_UNINSTALL_SERVICE_QUESTION, sz_ID_UNINSTALL_SERVICE_QUESTION, _countof(sz_ID_UNINSTALL_SERVICE_QUESTION));
   LoadString(hInstance, IDS_INSTALL_SERVICE_QUESTION, sz_ID_INSTALL_SERVICE_QUESTION, _countof(sz_ID_INSTALL_SERVICE_QUESTION));
   LoadString(hInstance, IDS_STOP_SERVICE_QUESTION, sz_ID_STOP_SERVICE_QUESTION, _countof(sz_ID_STOP_SERVICE_QUESTION));
   LoadString(hInstance, IDS_START_SERVICE_QUESTION, sz_ID_START_SERVICE_QUESTION, _countof(sz_ID_START_SERVICE_QUESTION));
   LoadString(hInstance, IDS_SYSTEM_CAPTION, sz_ID_SYSTEM_CAPTION, _countof(sz_ID_SYSTEM_CAPTION));
   LoadString(hInstance, IDS_SERVICE_CAPTION, sz_ID_SERVICE_CAPTION, _countof(sz_ID_SERVICE_CAPTION));
   LoadString(hInstance, IDS_FAILED_OPEN_SVC_MGR, sz_ID_FAILED_OPEN_SVC_MGR, _countof(sz_ID_FAILED_OPEN_SVC_MGR));
   LoadString(hInstance, IDS_FAILED_PERMISSION_DENIED, sz_ID_FAILED_PERMISSION_DENIED, _countof(sz_ID_FAILED_PERMISSION_DENIED));
   LoadString(hInstance, IDS_FAILED_CREATE_SVC, sz_ID_FAILED_CREATE_SVC, _countof(sz_ID_FAILED_CREATE_SVC));
   LoadString(hInstance, IDS_FAILED_SVC_NOT_INSTALLED, sz_ID_FAILED_SVC_NOT_INSTALLED, _countof(sz_ID_FAILED_SVC_NOT_INSTALLED));
   LoadString(hInstance, IDS_FAILED_OPEN_SVC, sz_ID_FAILED_OPEN_SVC, _countof(sz_ID_FAILED_OPEN_SVC));
   LoadString(hInstance, IDS_FAILED_QUERY_SVC_STATUS, sz_ID_FAILED_QUERY_SVC_STATUS, _countof(sz_ID_FAILED_QUERY_SVC_STATUS));
   LoadString(hInstance, IDS_FAILED_DELETE_SVC, sz_ID_FAILED_DELETE_SVC, _countof(sz_ID_FAILED_DELETE_SVC));
   LoadString(hInstance, IDS_WRONG_PASSWORD_RETRY, sz_ID_WRONG_PASSWORD_RETRY, _countof(sz_ID_WRONG_PASSWORD_RETRY));
   LoadString(hInstance, IDS_ERROR_CAPTION, sz_ID_ERROR_CAPTION, _countof(sz_ID_ERROR_CAPTION));
   LoadString(hInstance, IDS_UAC_DISABLED_REGISTRY, sz_ID_UAC_DISABLED_REGISTRY, _countof(sz_ID_UAC_DISABLED_REGISTRY));
   LoadString(hInstance, IDS_VERIFY_SAME_FOLDER, sz_ID_VERIFY_SAME_FOLDER, _countof(sz_ID_VERIFY_SAME_FOLDER));

   // LoadString calls for driver messages


  return 0;
}

#else

extern char sz_ID_FAILED_INIT[64];  //    "Failed to initialise the socket system"
extern char sz_ID_WINVNC_USAGE[64];  //   "NetXMS VNC Server Usage"
extern char sz_ID_ANOTHER_INST[64];  //   "Another instance of NetXMS VNC Server is already running"
extern char sz_ID_NO_EXIST_INST[64];  // "No existing instance of NetXMS VNC Server could be contacted"
extern char sz_ID_UNABLE_INST[64];  //    "Unable to install NetXMS VNC Server service"
extern char sz_ID_SCM_NOT_HERE[128];  // "The SCM could not be contacted - the NetXMS VNC Server service was not installed"
extern char sz_ID_SERV_NOT_REG[64];   // "The NetXMS VNC Server service could not be registered"
extern char sz_ID_SERV_FAIL_ST[64];  //   "The NetXMS VNC Server service failed to start"
extern char sz_ID_SERV_CT_MISS[128];  // "The Service Control Manager could not be contacted - the NetXMS VNC Server service was not registered"
extern char sz_ID_SERV_OLD_REG[64];  //   "The NetXMS VNC Server service is already registered"
extern char sz_ID_SERVHELP_UNAB[128]; // "WARNING:Unable to install the ServiceHelper hook\nGlobal user-specific registry settings will not be loaded"
extern char sz_ID_SERV_CT_UNREG[128]; // "The Service Control Manager could not be contacted - the NetXMS VNC Server service was not unregistered"
extern char sz_ID_SERV_NOT_UNRG[64];  //  "The NetXMS VNC Server service could not be unregistered"
extern char sz_ID_SERV_NCONTACT[64];  //  "The NetXMS VNC Server service could not be contacted"
extern char sz_ID_SERVHELP_NREM[126]; // "WARNING:The ServiceHelper hook entry could not be removed from the registry"
extern char sz_ID_SERV_NOT_STOP[64];  //  "The NetXMS VNC Server service could not be stopped"
extern char sz_ID_SERV_MK_UNREG[128];  // "The NetXMS VNC Server service is already marked to be unregistered"
extern char sz_ID_SERV_NT_FOUND[64];
extern char sz_ID_WINVNC_ERROR[64];
extern char sz_ID_WINVNC_WARNIN[64];  //  "NetXMS VNC Server - Warning"
extern char sz_ID_NO_PASSWD_NO_OVERRIDE_ERR[200];
extern char sz_ID_NO_PASSWD_NO_OVERRIDE_WARN[160];
extern char sz_ID_NO_PASSWD_NO_LOGON_WARN [192]; // "WARNING : This machine has no default password set. NetXMS VNC Server will present the Default Properties dialog now to allow one to be entered.";
extern char sz_ID_NO_OVERRIDE_ERR [200];
extern char sz_ID_NO_CURRENT_USER_ERR [128]; // = "The NetXMS VNC Server settings for the current user are unavailable at present.";
extern char sz_ID_CANNOT_EDIT_DEFAULT_PREFS [128]; // = "You do not have sufficient priviliges to edit the default local NetXMS VNC Server settings.";
extern char sz_ID_NO_PASSWORD_WARN [200]; 
extern char sz_ID_MB1 [10]; //  "MB1";
extern char sz_ID_WVNC [10]; //  "WVNC";
extern char sz_ID_WARNING [64] ; //  "WARNING";
extern char sz_ID_DESKTOP_BITBLT_ROOT [128]; //   "vncDesktop : root device doesn't support BitBlt\n"       "NetXMS VNC Server cannot be used with this graphics device driver";
extern char sz_ID_DESKTOP_BITBLT_MEM [128];  //   "vncDesktop : memory device doesn't support GetDIBits\n"  "NetXMS VNC Server cannot be used with this graphics device driver";
extern char sz_ID_DESKTOP_PLANAR_NOTC [128]; //   "vncDesktop : current display is PLANAR, not CHUNKY!\n"   "NetXMS VNC Server cannot be used with this graphics device driver";
extern char sz_ID_SERV_SUCCESS_INST[200];
extern char sz_ID_SERV_SUCCESS_REG[200];
extern char sz_ID_SERV_SUCCESS_UNREG[64]; //    "The NetXMS VNC Server service has been unregistered";
extern char sz_ID_ULTRAVNC_WARNING [64]; //     "NetXMS VNC Server - Warning";


extern char sz_ID_CURRENT_USER_PROP [64]; //   "NetXMS VNC Server: Current User Properties"
extern char sz_ID_DEFAULT_SYST_PROP [64]; //  "NetXMS VNC Server: Default Local System Properties"
extern char sz_ID_AUTOREJECT_U [64] ; //  "AutoReject:%u"
extern char sz_ID_AUTOACCEPT_U [64] ; //  "AutoReject:%u"
extern char sz_ID_CADERROR [128];
extern char sz_ID_CADERRORFILE [128];
extern char sz_ID_CADPERMISSION [128];

// New string declarations for hardcoded MessageBoxSecure strings
extern char sz_ID_WINDOWS_XP_SPECIAL_BUILD[64];
extern char sz_ID_WARNING_CAPTION[64];
extern char sz_ID_ERROR_OS_NOT_SUPPORTED[64];
extern char sz_ID_UNSUPPORTED_OS_CAPTION[64];
extern char sz_ID_KILL_VIEWERS_QUESTION[128];
extern char sz_ID_RESTART_SERVER_QUESTION[128];
extern char sz_ID_CLOSE_SERVER_QUESTION[128];
extern char sz_ID_REBOOT_SYSTEM_QUESTION[128];
extern char sz_ID_FORCE_REBOOT_QUESTION[128];
extern char sz_ID_UNINSTALL_SERVICE_QUESTION[128];
extern char sz_ID_INSTALL_SERVICE_QUESTION[128];
extern char sz_ID_STOP_SERVICE_QUESTION[128];
extern char sz_ID_START_SERVICE_QUESTION[128];
extern char sz_ID_SYSTEM_CAPTION[64];
extern char sz_ID_SERVICE_CAPTION[64];
extern char sz_ID_FAILED_OPEN_SVC_MGR[128];
extern char sz_ID_FAILED_PERMISSION_DENIED[128];
extern char sz_ID_FAILED_CREATE_SVC[128];
extern char sz_ID_FAILED_SVC_NOT_INSTALLED[128];
extern char sz_ID_FAILED_OPEN_SVC[128];
extern char sz_ID_FAILED_QUERY_SVC_STATUS[128];
extern char sz_ID_FAILED_DELETE_SVC[128];
extern char sz_ID_WRONG_PASSWORD_RETRY[128];
extern char sz_ID_ERROR_CAPTION[64];
extern char sz_ID_UAC_DISABLED_REGISTRY[128];
extern char sz_ID_VERIFY_SAME_FOLDER[256];

// Driver message string declarations

// Function to reload localization strings
extern int Load_Localization(HINSTANCE hInstance);

#endif
