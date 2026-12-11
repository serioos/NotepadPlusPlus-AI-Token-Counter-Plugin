#include "TokenPanel.h"

#include <algorithm>

#include "StringFormat.h"
#include "npp/Docking.h"

namespace tokencount {

namespace {

constexpr wchar_t kPanelClassName[] = L"TokenCountDockPanelClass";
constexpr int kIdEncodingCombo = 1001;

} // namespace

TokenPanel::~TokenPanel() {
    destroy();
}

bool TokenPanel::create(
    HINSTANCE hInst,
    HWND hParent,
    Encoding initialEncoding,
    EncodingChangedCallback onEncodingChanged,
    VisibilityChangedCallback onVisibilityChanged) {
    if (hwnd_) {
        return true;
    }
    hInst_ = hInst;
    initialEncoding_ = initialEncoding;
    onEncodingChanged_ = std::move(onEncodingChanged);
    onVisibilityChanged_ = std::move(onVisibilityChanged);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &TokenPanel::windowProc;
    wc.hInstance = hInst_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.lpszClassName = kPanelClassName;
    if (RegisterClassExW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
        classRegistered_ = true;
    } else {
        return false;
    }

    hwnd_ = CreateWindowExW(
        0,
        kPanelClassName,
        L"AI Token Counter",
        WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
        0, 0, 340, 150,
        hParent,
        nullptr,
        hInst_,
        this);

    if (hwnd_) {
        updateTheme(hParent);
    }
    return hwnd_ != nullptr;
}

void TokenPanel::destroyBrushes() {
    if (hBgBrush_) {
        DeleteObject(hBgBrush_);
        hBgBrush_ = nullptr;
    }
}

void TokenPanel::destroy() {
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    hScopeLabel_ = nullptr;
    hTokenValue_ = nullptr;
    hDetailsLabel_ = nullptr;
    hEncodingLabel_ = nullptr;
    hEncodingCombo_ = nullptr;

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
    destroyBrushes();

    if (classRegistered_ && hInst_) {
        UnregisterClassW(kPanelClassName, hInst_);
        classRegistered_ = false;
    }
}

void TokenPanel::computeMetrics() {
    HDC hdc = GetDC(hwnd_);
    if (!hdc) {
        return;
    }

    auto measureLineHeight = [&](HFONT font, int fallback) -> int {
        HGDIOBJ oldFont = font ? SelectObject(hdc, font) : nullptr;
        TEXTMETRICW tm{};
        const int h = GetTextMetricsW(hdc, &tm) ? (tm.tmHeight + tm.tmExternalLeading + 4) : fallback;
        if (oldFont) {
            SelectObject(hdc, oldFont);
        }
        return std::max(fallback, h);
    };

    lineHeight_ = measureLineHeight(hFontNormal_, 20);
    largeLineHeight_ = measureLineHeight(hFontLarge_, 34);
    comboHeight_ = std::max(lineHeight_ + 4, 24);
    margin_ = std::max(10, lineHeight_ / 2);

    HGDIOBJ oldFont = hFontNormal_ ? SelectObject(hdc, hFontNormal_) : nullptr;
    SIZE encSize{};
    const wchar_t* encLabel = L"Encoding:";
    if (GetTextExtentPoint32W(hdc, encLabel, 9, &encSize)) {
        encodingLabelWidth_ = encSize.cx + 8;
    }
    if (oldFont) {
        SelectObject(hdc, oldFont);
    }

    ReleaseDC(hwnd_, hdc);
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

    computeMetrics();

    hScopeLabel_ = CreateWindowExW(
        0, L"STATIC", L"Scope: Whole Tab",
        WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
        margin_, margin_, 260, lineHeight_, hwnd_, nullptr, hInst_, nullptr);

    hTokenValue_ = CreateWindowExW(
        0, L"STATIC", L"0 tokens",
        WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
        margin_, margin_ + lineHeight_, 260, largeLineHeight_, hwnd_, nullptr, hInst_, nullptr);

    hDetailsLabel_ = CreateWindowExW(
        0, L"STATIC", L"Characters: 0   |   UTF-8 Bytes: 0",
        WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
        margin_, margin_ + lineHeight_ + largeLineHeight_, 280, lineHeight_, hwnd_, nullptr, hInst_, nullptr);

    hEncodingLabel_ = CreateWindowExW(
        0, L"STATIC", L"Encoding:",
        WS_CHILD | WS_VISIBLE | SS_LEFT | SS_NOPREFIX,
        margin_, margin_ + lineHeight_ * 2 + largeLineHeight_, encodingLabelWidth_, lineHeight_, hwnd_, nullptr, hInst_, nullptr);

    hEncodingCombo_ = CreateWindowExW(
        0, L"COMBOBOX", L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
        margin_ + encodingLabelWidth_ + 6,
        margin_ + lineHeight_ * 2 + largeLineHeight_,
        220,
        comboHeight_ * 5,
        hwnd_,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdEncodingCombo)),
        hInst_,
        nullptr);

    const std::wstring o200kLabel = utf8ToWide(getEncodingInfo(Encoding::O200K_BASE).displayLabel);
    const std::wstring cl100kLabel = utf8ToWide(getEncodingInfo(Encoding::CL100K_BASE).displayLabel);
    SendMessageW(hEncodingCombo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(o200kLabel.c_str()));
    SendMessageW(hEncodingCombo_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(cl100kLabel.c_str()));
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

    RECT rc{};
    GetClientRect(hwnd_, &rc);
    layoutControls(rc.right - rc.left, rc.bottom - rc.top);
}

void TokenPanel::layoutControls(int width, int height) {
    (void)height;
    const int contentWidth = std::max(160, width - margin_ * 2);
    const int gap = std::max(4, margin_ / 2);

    int y = margin_;
    if (hScopeLabel_) {
        MoveWindow(hScopeLabel_, margin_, y, contentWidth, lineHeight_, TRUE);
    }
    y += lineHeight_ + 2;

    if (hTokenValue_) {
        MoveWindow(hTokenValue_, margin_, y, contentWidth, largeLineHeight_, TRUE);
    }
    y += largeLineHeight_ + gap;

    if (hDetailsLabel_) {
        MoveWindow(hDetailsLabel_, margin_, y, contentWidth, lineHeight_, TRUE);
    }
    y += lineHeight_ + gap + 2;

    if (hEncodingLabel_) {
        MoveWindow(hEncodingLabel_, margin_, y + 3, encodingLabelWidth_, lineHeight_, TRUE);
    }
    if (hEncodingCombo_) {
        const int comboX = margin_ + encodingLabelWidth_ + 6;
        const int comboWidth = std::max(140, contentWidth - encodingLabelWidth_ - 6);
        MoveWindow(hEncodingCombo_, comboX, y, comboWidth, comboHeight_ * 5, TRUE);
    }
}

void TokenPanel::updateTheme(HWND hNpp) {
    if (!hwnd_ || !hNpp) {
        return;
    }

    destroyBrushes();
    darkMode_ = (SendMessageW(hNpp, NPPM_ISDARKMODEENABLED, 0, 0) != 0);
    if (darkMode_) {
        NppDarkMode::Colors colors{};
        if (SendMessageW(hNpp, NPPM_GETDARKMODECOLORS, sizeof(colors), reinterpret_cast<LPARAM>(&colors)) != 0) {
            darkColors_ = colors;
        } else {
            darkColors_.background = RGB(32, 32, 32);
            darkColors_.softerBackground = RGB(56, 56, 56);
            darkColors_.text = RGB(224, 224, 224);
        }
        hBgBrush_ = CreateSolidBrush(darkColors_.background);
    }

    SendMessageW(
        hNpp,
        NPPM_DARKMODESUBCLASSANDTHEME,
        static_cast<WPARAM>(NppDarkMode::dmfHandleChange),
        reinterpret_cast<LPARAM>(hwnd_));
    InvalidateRect(hwnd_, nullptr, TRUE);
    RedrawWindow(hwnd_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW);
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

        case WM_SHOWWINDOW:
            if (onVisibilityChanged_) {
                onVisibilityChanged_(wParam != FALSE);
            }
            return DefWindowProcW(hwnd_, msg, wParam, lParam);

        case WM_NOTIFY: {
            const auto* nmhdr = reinterpret_cast<const NMHDR*>(lParam);
            if (nmhdr && nmhdr->code == DMN_CLOSE && onVisibilityChanged_) {
                onVisibilityChanged_(false);
            }
            return 0;
        }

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

        case WM_ERASEBKGND:
            if (darkMode_ && hBgBrush_) {
                HDC hdc = reinterpret_cast<HDC>(wParam);
                RECT rc{};
                GetClientRect(hwnd_, &rc);
                FillRect(hdc, &rc, hBgBrush_);
                return 1;
            }
            return DefWindowProcW(hwnd_, msg, wParam, lParam);

        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            if (darkMode_ && hBgBrush_) {
                SetTextColor(hdc, darkColors_.text);
                SetBkColor(hdc, darkColors_.background);
                return reinterpret_cast<LRESULT>(hBgBrush_);
            }
            SetBkMode(hdc, TRANSPARENT);
            return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE));
        }

        default:
            return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }
}

} // namespace tokencount
