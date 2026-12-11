#include "TokenPanel.h"

#include <commctrl.h>

#include <algorithm>
#include <sstream>

namespace tokencount {

namespace {

constexpr wchar_t kPanelClassName[] = L"TokenCountDockPanelClass";
constexpr int kIdEncodingCombo = 1001;

std::wstring formatWithCommas(size_t value) {
    std::wstring s = std::to_wstring(value);
    int insertPos = static_cast<int>(s.length()) - 3;
    while (insertPos > 0) {
        s.insert(static_cast<size_t>(insertPos), L",");
        insertPos -= 3;
    }
    return s;
}

} // namespace

TokenPanel::~TokenPanel() {
    destroy();
}

bool TokenPanel::create(HINSTANCE hInst, HWND hParent, Encoding initialEncoding, EncodingChangedCallback onEncodingChanged) {
    if (hwnd_) {
        return true;
    }
    hInst_ = hInst;
    initialEncoding_ = initialEncoding;
    onEncodingChanged_ = std::move(onEncodingChanged);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &TokenPanel::windowProc;
    wc.hInstance = hInst_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.lpszClassName = kPanelClassName;
    RegisterClassExW(&wc);

    hwnd_ = CreateWindowExW(
        0,
        kPanelClassName,
        L"AI Token Counter",
        WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
        0, 0, 320, 140,
        hParent,
        nullptr,
        hInst_,
        this);

    return hwnd_ != nullptr;
}

void TokenPanel::destroy() {
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    if (hFontNormal_) {
        DeleteObject(hFontNormal_);
        hFontNormal_ = nullptr;
    }
    if (hFontBold_) {
        DeleteObject(hFontBold_);
        hFontBold_ = nullptr;
    }
    if (hFontLarge_) {
        DeleteObject(hFontLarge_);
        hFontLarge_ = nullptr;
    }
    visible_ = false;
}

void TokenPanel::createControls() {
    NONCLIENTMETRICSW ncm{};
    ncm.cbSize = sizeof(ncm);
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)) {
        hFontNormal_ = CreateFontIndirectW(&ncm.lfMessageFont);

        LOGFONTW lfBold = ncm.lfMessageFont;
        lfBold.lfWeight = FW_SEMIBOLD;
        hFontBold_ = CreateFontIndirectW(&lfBold);

        LOGFONTW lfLarge = ncm.lfMessageFont;
        lfLarge.lfHeight = (lfLarge.lfHeight < 0) ? (lfLarge.lfHeight * 18 / 10) : -24;
        lfLarge.lfWeight = FW_BOLD;
        hFontLarge_ = CreateFontIndirectW(&lfLarge);
    }

    hScopeLabel_ = CreateWindowExW(
        0, L"STATIC", L"Scope: Whole Tab",
        WS_CHILD | WS_VISIBLE | SS_LEFT,
        12, 10, 260, 20, hwnd_, nullptr, hInst_, nullptr);

    hTokenValue_ = CreateWindowExW(
        0, L"STATIC", L"0 tokens",
        WS_CHILD | WS_VISIBLE | SS_LEFT,
        12, 32, 260, 32, hwnd_, nullptr, hInst_, nullptr);

    hDetailsLabel_ = CreateWindowExW(
        0, L"STATIC", L"Characters: 0   |   UTF-8 Bytes: 0",
        WS_CHILD | WS_VISIBLE | SS_LEFT,
        12, 68, 280, 20, hwnd_, nullptr, hInst_, nullptr);

    hEncodingLabel_ = CreateWindowExW(
        0, L"STATIC", L"Encoding:",
        WS_CHILD | WS_VISIBLE | SS_LEFT,
        12, 98, 68, 20, hwnd_, nullptr, hInst_, nullptr);

    hEncodingCombo_ = CreateWindowExW(
        0, L"COMBOBOX", L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
        82, 94, 220, 120, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdEncodingCombo)), hInst_, nullptr);

    SendMessageW(hEncodingCombo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"o200k_base (GPT-4o / o1 / o3)"));
    SendMessageW(hEncodingCombo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"cl100k_base (GPT-4 / GPT-3.5)"));
    setSelectedEncoding(initialEncoding_);

    if (hFontBold_) {
        SendMessageW(hScopeLabel_, WM_SETFONT, reinterpret_cast<WPARAM>(hFontBold_), TRUE);
    }
    if (hFontLarge_) {
        SendMessageW(hTokenValue_, WM_SETFONT, reinterpret_cast<WPARAM>(hFontLarge_), TRUE);
    }
    if (hFontNormal_) {
        SendMessageW(hDetailsLabel_, WM_SETFONT, reinterpret_cast<WPARAM>(hFontNormal_), TRUE);
        SendMessageW(hEncodingLabel_, WM_SETFONT, reinterpret_cast<WPARAM>(hFontNormal_), TRUE);
        SendMessageW(hEncodingCombo_, WM_SETFONT, reinterpret_cast<WPARAM>(hFontNormal_), TRUE);
    }
}

void TokenPanel::layoutControls(int width, int height) {
    (void)height;
    const int margin = 12;
    const int contentWidth = std::max(160, width - margin * 2);

    if (hScopeLabel_) {
        MoveWindow(hScopeLabel_, margin, 10, contentWidth, 20, TRUE);
    }
    if (hTokenValue_) {
        MoveWindow(hTokenValue_, margin, 32, contentWidth, 32, TRUE);
    }
    if (hDetailsLabel_) {
        MoveWindow(hDetailsLabel_, margin, 68, contentWidth, 20, TRUE);
    }
    if (hEncodingLabel_) {
        MoveWindow(hEncodingLabel_, margin, 98, 68, 22, TRUE);
    }
    if (hEncodingCombo_) {
        const int comboWidth = std::max(140, contentWidth - 74);
        MoveWindow(hEncodingCombo_, margin + 74, 94, comboWidth, 120, TRUE);
    }
}

void TokenPanel::setSelectedEncoding(Encoding enc) {
    if (!hEncodingCombo_) {
        return;
    }
    updatingCombo_ = true;
    SendMessageW(hEncodingCombo_, CB_SETCURSEL, static_cast<WPARAM>(enc), 0);
    updatingCombo_ = false;
}

void TokenPanel::updateDisplay(const PanelDisplayState& state) {
    if (!hwnd_) {
        return;
    }

    setSelectedEncoding(state.encoding);

    if (state.hasError) {
        SetWindowTextW(hScopeLabel_, L"Tokenizer Error");
        SetWindowTextW(hTokenValue_, L"-- tokens");
        SetWindowTextW(hDetailsLabel_, state.errorText.c_str());
        return;
    }

    const wchar_t* scopeText = state.isSelection ? L"Scope: Selected Text" : L"Scope: Whole Tab";
    SetWindowTextW(hScopeLabel_, scopeText);

    if (state.isLoading) {
        SetWindowTextW(hTokenValue_, L"Counting...");
        return;
    }

    std::wstring tokenLine = formatWithCommas(state.stats.tokens) +
                             (state.stats.tokens == 1 ? L" token" : L" tokens");
    SetWindowTextW(hTokenValue_, tokenLine.c_str());

    std::wstring details = L"Characters: " + formatWithCommas(state.stats.characters) +
                           L"   |   UTF-8 Bytes: " + formatWithCommas(state.stats.bytes);
    SetWindowTextW(hDetailsLabel_, details.c_str());
}

LRESULT CALLBACK TokenPanel::windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    TokenPanel* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = reinterpret_cast<TokenPanel*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<TokenPanel*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) {
        return self->handleMessage(msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT TokenPanel::handleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CREATE:
            createControls();
            return 0;

        case WM_SIZE:
            layoutControls(LOWORD(lParam), HIWORD(lParam));
            return 0;

        case WM_COMMAND:
            if (LOWORD(wParam) == kIdEncodingCombo && HIWORD(wParam) == CBN_SELCHANGE && !updatingCombo_) {
                const LRESULT idx = SendMessageW(hEncodingCombo_, CB_GETCURSEL, 0, 0);
                if (idx == 0 || idx == 1) {
                    if (onEncodingChanged_) {
                        onEncodingChanged_(static_cast<Encoding>(idx));
                    }
                }
            }
            return 0;

        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            SetBkMode(hdc, TRANSPARENT);
            return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE));
        }

        default:
            return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
}

} // namespace tokencount
