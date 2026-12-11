#pragma once

#include <windows.h>

#include <functional>
#include <string>

#include "BpeTokenizer.h"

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

    TokenPanel() = default;
    ~TokenPanel();

    bool create(HINSTANCE hInst, HWND hParent, Encoding initialEncoding, EncodingChangedCallback onEncodingChanged);
    void destroy();

    HWND hwnd() const { return hwnd_; }
    bool isVisible() const { return visible_; }
    void setVisible(bool visible) { visible_ = visible; }

    void updateDisplay(const PanelDisplayState& state);
    void setSelectedEncoding(Encoding enc);

private:
    static LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    LRESULT handleMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    void createControls();
    void layoutControls(int width, int height);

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

    bool visible_ = false;
    bool updatingCombo_ = false;
    Encoding initialEncoding_ = Encoding::O200K_BASE;
    EncodingChangedCallback onEncodingChanged_;
};

} // namespace tokencount
