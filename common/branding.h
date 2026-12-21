// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#define NXVNC_VENDOR_FOLDER "NetXMS"
#define NXVNC_PRODUCT_FOLDER "VNC Server"
#define NXVNC_INI_NAME "nxvnc.ini"
#define NXVNC_INI_SECTION "nxvnc"

#define NXVNC_PRODUCT_NAME "NetXMS VNC Server"
#define NXVNC_SERVICE_NAME "nxvnc"
#define NXVNC_CONTROL_APPLY 128
#define NXVNC_SERVICE_DESCRIPTION "Provides remote desktop access over VNC (RFB)"

// Shared by the service and its session worker; event and mapping names share one namespace.
#define NXVNC_EVENT_SESSION "Global\\nxvnc_session"
#define NXVNC_EVENT_CAD "Global\\nxvnc_cad"
#define NXVNC_EVENT_PRECONNECT "Global\\nxvnc_preconnect"
#define NXVNC_EVENT_END_SESSION "Global\\nxvnc_end_session"
#define NXVNC_MAPPING_PRECONNECT "Global\\nxvnc_preconnect_state"

#define NXVNC_INSTANCE_MUTEX "nxvnc_instance"
// Global, so setup sees an app open in any session.
#define NXVNC_SETTINGS_MUTEX "Global\\nxvnc_settings"

#define NXVNC_TRAY_CLASS "nxvnc tray icon"
#define NXVNC_DESKTOP_SINK_CLASS "nxvnc desktop sink"
#define NXVNC_BLACKSCREEN_CLASS "nxvnc_blackscreen"
#define NXVNC_BORDERSCREEN_CLASS "nxvnc_borderscreen"

#define NXVNC_LANG_DLL_PREFIX "nxvnclang_"
