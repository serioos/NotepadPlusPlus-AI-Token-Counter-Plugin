#pragma once

#include <windows.h>

// Container indices for Notepad++ Docking Manager
#define CONT_LEFT 0
#define CONT_RIGHT 1
#define CONT_TOP 2
#define CONT_BOTTOM 3
#define DOCKCONT_MAX 4

// Mask flags for plugin dockable dialogs
#define DWS_ICONTAB 0x00000001
#define DWS_ICONBAR 0x00000002
#define DWS_ADDINFO 0x00000004
#define DWS_USEOWNDARKMODE 0x00000008
#define DWS_PARAMSALL (DWS_ICONTAB | DWS_ICONBAR | DWS_ADDINFO)

// Default docking positions for first call
#define DWS_DF_CONT_LEFT (CONT_LEFT << 28)
#define DWS_DF_CONT_RIGHT (CONT_RIGHT << 28)
#define DWS_DF_CONT_TOP (CONT_TOP << 28)
#define DWS_DF_CONT_BOTTOM (CONT_BOTTOM << 28)
#define DWS_DF_FLOATING 0x80000000

// Docking Manager WM_NOTIFY codes
#define DMN_FIRST 1050
#define DMN_CLOSE (DMN_FIRST + 1)
#define DMN_DOCK (DMN_FIRST + 2)
#define DMN_FLOAT (DMN_FIRST + 3)

struct tTbData {
    HWND hClient;                 // Client window handle
    const wchar_t* pszName;       // Name shown in docking tab/title bar
    int dlgID;                    // Index in FuncItem array
    UINT uMask;                   // DWS_* mask flags
    HICON hIconTab;               // Optional tab icon
    const wchar_t* pszAddInfo;    // Optional additional title bar text
    RECT rcFloat;                 // Internal: floating position
    int iPrevCont;                // Internal: previous container
    const wchar_t* pszModuleName; // DLL filename (e.g., L"TokenCount.dll")
};
