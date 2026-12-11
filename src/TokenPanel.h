#pragma once

#include <windows.h>

#include <functional>
#include <string>

#include "BpeTokenizer.h"
#include "npp/Notepad_plus_msgs.h"

namespace tokencount {

struct PanelDisplayState {
    bool isSelection = false;
    bool isLoading = false;
    bool hasError = false;
    TokenStats stats{};
    Encoding encoding = Encoding::O200K_BASE;
    std::wstring errorText;
};

class TokenPanel {
public:
    using EncodingChangedCallback = std::function<void(Encoding)>;
    using VisibilityChangedCallback = std::function<void(bool)>;

    TokenPanel() = default;
    ~TokenPanel();

    bool create(
        HINSTANCE hInst,
        HWND hParent,
        Encoding initialEncoding,
        EncodingChangedCallback onEncodingChanged,
        VisibilityChangedCallback onVisibilityChanged);
    void destroy();

    HWND hwnd() const { return hwnd_; }

    void updateDisplay(const PanelDisplayState& state);
    void setSelectedEncoding(Encoding enc);
    void updateTheme(HWND hNpp);

private:
    static LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT handleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    void createControls();
    void computeMetrics();
    void layoutControls(int width, int height);
    void destroyBrushes();

    HINSTANCE hInst_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND hScopeLabel_ = nullptr;
    HWND hTokenValue_ = nullptr;
    HWND hDetailsLabel_ = nullptr;
    HWND hEncodingLabel_ = nullptr;
    HWND hEncodingCombo_ = nullptr;

    HFONT hFontNormal_ = nullptr;
    HFONT hFontLarge_ = nullptr;
    HFONT hFontBold_ = nullptr;

    bool darkMode_ = false;
    NppDarkMode::Colors darkColors_{};
    HBRUSH hBgBrush_ = nullptr;

    int margin_ = 12;
    int lineHeight_ = 20;
    int largeLineHeight_ = 34;
    int comboHeight_ = 24;
    int encodingLabelWidth_ = 72;

    bool classRegistered_ = false;
    bool updatingCombo_ = false;
    Encoding initialEncoding_ = Encoding::O200K_BASE;
    EncodingChangedCallback onEncodingChanged_;
    VisibilityChangedCallback onVisibilityChanged_;
};

} // namespace tokencount
