#pragma once

#include <cstddef>
#include <cstdint>

using uptr_t = uintptr_t;
using sptr_t = intptr_t;
using Sci_Position = ptrdiff_t;
using Sci_PositionU = size_t;

// Scintilla codepage constants
#define SC_CP_UTF8 65001

// Scintilla messages used by TokenCount
#define SCI_GETLENGTH 2006
#define SCI_GETCODEPAGE 2137
#define SCI_GETSELECTIONSTART 2143
#define SCI_GETSELECTIONEND 2145
#define SCI_GETSELTEXT 2161
#define SCI_GETTEXT 2182
#define SCI_GETTEXTLENGTH 2183
#define SCI_GETSELECTIONS 2570
#define SCI_GETSELECTIONEMPTY 2650

// Scintilla update flags for SCN_UPDATEUI
#define SC_UPDATE_CONTENT 0x01
#define SC_UPDATE_SELECTION 0x02
#define SC_UPDATE_V_SCROLL 0x04
#define SC_UPDATE_H_SCROLL 0x08

// Scintilla modification flags
#define SC_MOD_INSERTTEXT 0x01
#define SC_MOD_DELETETEXT 0x02

// Scintilla notification codes
#define SCN_UPDATEUI 2007
#define SCN_MODIFIED 2008

struct Sci_NotifyHeader {
    void* hwndFrom;
    uptr_t idFrom;
    unsigned int code;
};

struct SCNotification {
    Sci_NotifyHeader nmhdr;
    Sci_Position position;
    int ch;
    int modifiers;
    int modificationType;
    const char* text;
    Sci_Position length;
    Sci_Position linesAdded;
    int message;
    uptr_t wParam;
    sptr_t lParam;
    Sci_Position line;
    int foldLevelNow;
    int foldLevelPrev;
    int margin;
    int listType;
    int x;
    int y;
    int token;
    Sci_Position annotationLinesAdded;
    int updated;
    int listCompletionMethod;
    int characterSource;
};
