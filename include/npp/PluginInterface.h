#pragma once

#include "Scintilla.h"
#include "Notepad_plus_msgs.h"

constexpr int nbChar = 64;

struct NppData {
    HWND _nppHandle = nullptr;
    HWND _scintillaMainHandle = nullptr;
    HWND _scintillaSecondHandle = nullptr;
};

using PFUNCSETINFO = void(__cdecl*)(NppData);
using PFUNCPLUGINCMD = void(__cdecl*)();
using PBENOTIFIED = void(__cdecl*)(SCNotification*);
using PMESSAGEPROC = LRESULT(__cdecl*)(UINT Message, WPARAM wParam, LPARAM lParam);
using PFUNCGETNAME = const wchar_t*(__cdecl*)();

struct ShortcutKey {
    bool _isCtrl = false;
    bool _isAlt = false;
    bool _isShift = false;
    UCHAR _key = 0;
};

struct FuncItem {
    wchar_t _itemName[nbChar] = { L'\0' };
    PFUNCPLUGINCMD _pFunc = nullptr;
    int _cmdID = 0;
    bool _init2Check = false;
    ShortcutKey* _pShKey = nullptr;
};

using PFUNCGETFUNCSARRAY = FuncItem*(__cdecl*)(int*);

extern "C" {
__declspec(dllexport) void setInfo(NppData notepadPlusData);
__declspec(dllexport) const wchar_t* getName();
__declspec(dllexport) FuncItem* getFuncsArray(int* nbF);
__declspec(dllexport) void beNotified(SCNotification* notifyCode);
__declspec(dllexport) LRESULT messageProc(UINT Message, WPARAM wParam, LPARAM lParam);
__declspec(dllexport) BOOL isUnicode();
}
