#include "PluginController.h"

#include <cwchar>
#include <sstream>

#include "npp/Docking.h"

namespace tokencount {

namespace {

constexpr wchar_t kMsgWindowClass[] = L"TokenCountMsgOnlyWindow";
constexpr UINT_PTR kDebounceTimerId = 1;
constexpr UINT kDebounceDelayMs = 150;
constexpr UINT kImmediateDelayMs = 20;
constexpr UINT kWmTokenResult = WM_APP + 101;

constexpr int kCmdTogglePanel = 0;
constexpr int kCmdCountNow = 1;
constexpr int kCmdSep1 = 2;
constexpr int kCmdToggleStatusBar = 3;
constexpr int kCmdSep2 = 4;
constexpr int kCmdSelectO200k = 5;
constexpr int kCmdSelectCl100k = 6;
constexpr int kCmdSep3 = 7;
constexpr int kCmdAbout = 8;
constexpr int kNumFuncs = 9;

ShortcutKey gTogglePanelShortcut{ true, true, false, 'T' }; // Ctrl+Alt+T
FuncItem gFuncItems[kNumFuncs]{};

void trampolineTogglePanel() { PluginController::instance().cmdTogglePanel(); }
void trampolineCountNow() { PluginController::instance().cmdCountNowDialog(); }
void trampolineToggleStatusBar() { PluginController::instance().cmdToggleStatusBar(); }
void trampolineSelectO200k() { PluginController::instance().cmdSelectO200k(); }
void trampolineSelectCl100k() { PluginController::instance().cmdSelectCl100k(); }
void trampolineAbout() { PluginController::instance().cmdAbout(); }

void initFuncItem(int index, const wchar_t* name, PFUNCPLUGINCMD fn, bool initCheck = false, ShortcutKey* shKey = nullptr) {
    wcsncpy_s(gFuncItems[index]._itemName, nbChar, name, _TRUNCATE);
    gFuncItems[index]._pFunc = fn;
    gFuncItems[index]._cmdID = 0;
    gFuncItems[index]._init2Check = initCheck;
    gFuncItems[index]._pShKey = shKey;
}

std::wstring formatWithCommas(size_t value) {
    std::wstring s = std::to_wstring(value);
    int insertPos = static_cast<int>(s.length()) - 3;
    while (insertPos > 0) {
        s.insert(static_cast<size_t>(insertPos), L",");
        insertPos -= 3;
    }
    return s;
}

std::wstring utf8ToWide(std::string_view utf8) {
    if (utf8.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) {
        return {};
    }
    std::wstring wide(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), needed);
    return wide;
}

} // namespace

PluginController& PluginController::instance() {
    static PluginController inst;
    return inst;
}

void PluginController::onDllAttach(HINSTANCE hInst) {
    hInst_ = hInst;
    initFuncItem(kCmdTogglePanel, L"Toggle Token Panel", &trampolineTogglePanel, false, &gTogglePanelShortcut);
    initFuncItem(kCmdCountNow, L"Count Tokens Now", &trampolineCountNow);
    initFuncItem(kCmdSep1, L"", nullptr);
    initFuncItem(kCmdToggleStatusBar, L"Show in Status Bar", &trampolineToggleStatusBar, true);
    initFuncItem(kCmdSep2, L"", nullptr);
    initFuncItem(kCmdSelectO200k, L"Encoding: o200k_base (GPT-4o / o1 / o3)", &trampolineSelectO200k, true);
    initFuncItem(kCmdSelectCl100k, L"Encoding: cl100k_base (GPT-4 / GPT-3.5)", &trampolineSelectCl100k, false);
    initFuncItem(kCmdSep3, L"", nullptr);
    initFuncItem(kCmdAbout, L"About AI Token Counter...", &trampolineAbout);
}

void PluginController::onDllDetach() {
    onNppShutdown();
}

void PluginController::setNppData(NppData data) {
    nppData_ = data;
}

FuncItem* PluginController::getFuncsArray(int* nbF) {
    if (nbF) {
        *nbF = kNumFuncs;
    }
    return gFuncItems;
}

void PluginController::beNotified(SCNotification* notifyCode) {
    if (!notifyCode) {
        return;
    }

    switch (notifyCode->nmhdr.code) {
        case NPPN_READY:
            onNppReady();
            break;

        case NPPN_SHUTDOWN:
            onNppShutdown();
            break;

        case NPPN_BUFFERACTIVATED:
        case NPPN_FILEOPENED:
        case NPPN_FILECLOSED:
        case NPPN_LANGCHANGED:
            if (nppReady_) {
                scheduleRecount(kImmediateDelayMs);
            }
            break;

        case SCN_UPDATEUI:
            if (nppReady_ && (notifyCode->updated & (SC_UPDATE_CONTENT | SC_UPDATE_SELECTION))) {
                scheduleRecount(kDebounceDelayMs);
            }
            break;

        case SCN_MODIFIED:
            if (nppReady_ && (notifyCode->modificationType & (SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT))) {
                scheduleRecount(kDebounceDelayMs);
            }
            break;

        default:
            break;
    }
}

LRESULT PluginController::messageProc(UINT /*message*/, WPARAM /*wParam*/, LPARAM /*lParam*/) {
    return TRUE;
}

void PluginController::onNppReady() {
    nppReady_ = true;
    loadSettings();
    ensureMessageWindow();
    startWorker();
    updateMenuChecks();
    scheduleRecount(kImmediateDelayMs);
}

void PluginController::onNppShutdown() {
    nppReady_ = false;
    stopWorker();
    panel_.destroy();
    destroyMessageWindow();
}

void PluginController::ensureMessageWindow() {
    if (hMsgWnd_) {
        return;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &PluginController::messageWndProc;
    wc.hInstance = hInst_;
    wc.lpszClassName = kMsgWindowClass;
    RegisterClassExW(&wc);

    hMsgWnd_ = CreateWindowExW(
        0,
        kMsgWindowClass,
        L"",
        0,
        0, 0, 0, 0,
        HWND_MESSAGE,
        nullptr,
        hInst_,
        this);
}

void PluginController::destroyMessageWindow() {
    if (hMsgWnd_) {
        KillTimer(hMsgWnd_, kDebounceTimerId);
        DestroyWindow(hMsgWnd_);
        hMsgWnd_ = nullptr;
    }
}

LRESULT CALLBACK PluginController::messageWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_TIMER && wParam == kDebounceTimerId) {
        KillTimer(hwnd, kDebounceTimerId);
        PluginController::instance().triggerRecountNow();
        return 0;
    }
    if (msg == kWmTokenResult) {
        auto& ctrl = PluginController::instance();
        WorkResult res;
        {
            std::lock_guard<std::mutex> lock(ctrl.resultMutex_);
            res = ctrl.latestResult_;
        }
        if (res.generation == ctrl.generationCounter_.load(std::memory_order_acquire)) {
            ctrl.applyResultOnUiThread(res);
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void PluginController::scheduleRecount(UINT delayMs) {
    if (!hMsgWnd_) {
        return;
    }
    SetTimer(hMsgWnd_, kDebounceTimerId, delayMs, nullptr);
}

HWND PluginController::getCurrentScintilla() const {
    int currentView = 0;
    SendMessageW(nppData_._nppHandle, NPPM_GETCURRENTSCINTILLA, 0, reinterpret_cast<LPARAM>(&currentView));
    return (currentView == 0) ? nppData_._scintillaMainHandle : nppData_._scintillaSecondHandle;
}

std::string PluginController::convertToUtf8(const std::string& raw, int codePage) const {
    if (raw.empty() || codePage == SC_CP_UTF8) {
        return raw;
    }
    const UINT srcCp = (codePage > 0) ? static_cast<UINT>(codePage) : CP_ACP;
    const int wideLen = MultiByteToWideChar(srcCp, 0, raw.data(), static_cast<int>(raw.size()), nullptr, 0);
    if (wideLen <= 0) {
        return raw;
    }
    std::wstring wide(static_cast<size_t>(wideLen), L'\0');
    MultiByteToWideChar(srcCp, 0, raw.data(), static_cast<int>(raw.size()), wide.data(), wideLen);

    const int utf8Len = WideCharToMultiByte(CP_UTF8, 0, wide.data(), wideLen, nullptr, 0, nullptr, nullptr);
    if (utf8Len <= 0) {
        return raw;
    }
    std::string utf8(static_cast<size_t>(utf8Len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), wideLen, utf8.data(), utf8Len, nullptr, nullptr);
    return utf8;
}

bool PluginController::extractActiveTextUtf8(std::string& outUtf8, bool& outIsSelection) const {
    HWND hSci = getCurrentScintilla();
    if (!hSci || !IsWindow(hSci)) {
        outUtf8.clear();
        outIsSelection = false;
        return false;
    }

    const int codePage = static_cast<int>(SendMessageA(hSci, SCI_GETCODEPAGE, 0, 0));
    const bool selectionEmpty = (SendMessageA(hSci, SCI_GETSELECTIONEMPTY, 0, 0) != 0);

    std::string raw;
    if (!selectionEmpty) {
        // SCI_GETSELTEXT handles normal, rectangular, and multiple selections
        const LRESULT selSize = SendMessageA(hSci, SCI_GETSELTEXT, 0, 0);
        if (selSize > 0) {
            raw.resize(static_cast<size_t>(selSize) + 1, '\0');
            const LRESULT written = SendMessageA(hSci, SCI_GETSELTEXT, 0, reinterpret_cast<LPARAM>(raw.data()));
            size_t actualLen = (written > 0) ? static_cast<size_t>(written) : 0;
            while (actualLen > 0 && raw[actualLen - 1] == '\0') {
                --actualLen;
            }
            raw.resize(actualLen);
            outIsSelection = true;
        } else {
            outIsSelection = false;
        }
    } else {
        outIsSelection = false;
    }

    if (!outIsSelection) {
        const LRESULT docLen = SendMessageA(hSci, SCI_GETTEXTLENGTH, 0, 0);
        if (docLen > 0) {
            raw.resize(static_cast<size_t>(docLen) + 1, '\0');
            SendMessageA(hSci, SCI_GETTEXT, static_cast<WPARAM>(docLen + 1), reinterpret_cast<LPARAM>(raw.data()));
            raw.resize(static_cast<size_t>(docLen));
        }
    }

    outUtf8 = convertToUtf8(raw, codePage);
    return true;
}

void PluginController::triggerRecountNow() {
    std::string utf8;
    bool isSelection = false;
    if (!extractActiveTextUtf8(utf8, isSelection)) {
        return;
    }

    const uint64_t gen = generationCounter_.fetch_add(1, std::memory_order_acq_rel) + 1;

    if (utf8.size() > 250000 && panel_.hwnd() && IsWindowVisible(panel_.hwnd())) {
        PanelDisplayState loadingState;
        loadingState.isSelection = isSelection;
        loadingState.isLoading = true;
        loadingState.encoding = currentEncoding_;
        panel_.updateDisplay(loadingState);
    }

    {
        std::lock_guard<std::mutex> lock(workMutex_);
        pendingWork_.generation = gen;
        pendingWork_.encoding = currentEncoding_;
        pendingWork_.isSelection = isSelection;
        pendingWork_.utf8Text = std::move(utf8);
        hasPendingWork_ = true;
    }
    workCv_.notify_one();
}

void PluginController::startWorker() {
    if (workerThread_.joinable()) {
        return;
    }
    stopWorker_ = false;
    workerThread_ = std::thread(&PluginController::workerLoop, this);
}

void PluginController::stopWorker() {
    {
        std::lock_guard<std::mutex> lock(workMutex_);
        stopWorker_ = true;
    }
    workCv_.notify_all();
    if (workerThread_.joinable()) {
        workerThread_.join();
    }
}

std::shared_ptr<BpeTokenizer> PluginController::getOrLoadTokenizer(Encoding enc, std::string& errorOut) {
    const size_t idx = static_cast<size_t>(enc);
    if (idx >= 2) {
        errorOut = "Invalid encoding index.";
        return nullptr;
    }

    {
        std::lock_guard<std::mutex> lock(tokenizerMutex_);
        if (tokenizers_[idx] && tokenizers_[idx]->isLoaded()) {
            return tokenizers_[idx];
        }
    }

    const auto& info = getEncodingInfo(enc);
    const auto vocabPath = getPluginDirectory() / L"encodings" / utf8ToWide(info.filename);

    auto tok = std::make_shared<BpeTokenizer>();
    if (!tok->loadFromFile(enc, vocabPath, &errorOut)) {
        return nullptr;
    }

    std::lock_guard<std::mutex> lock(tokenizerMutex_);
    if (!tokenizers_[idx] || !tokenizers_[idx]->isLoaded()) {
        tokenizers_[idx] = tok;
    }
    return tokenizers_[idx];
}

void PluginController::workerLoop() {
    for (;;) {
        WorkItem item;
        {
            std::unique_lock<std::mutex> lock(workMutex_);
            workCv_.wait(lock, [this]() { return stopWorker_ || hasPendingWork_; });
            if (stopWorker_) {
                break;
            }
            item = std::move(pendingWork_);
            hasPendingWork_ = false;
        }

        WorkResult result;
        result.generation = item.generation;
        result.encoding = item.encoding;
        result.isSelection = item.isSelection;

        std::string err;
        auto tok = getOrLoadTokenizer(item.encoding, err);
        if (!tok) {
            result.hasError = true;
            result.errorText = utf8ToWide(err);
        } else {
            result.stats = tok->analyze(item.utf8Text);
        }

        {
            std::lock_guard<std::mutex> lock(resultMutex_);
            latestResult_ = result;
        }

        if (hMsgWnd_) {
            PostMessageW(hMsgWnd_, kWmTokenResult, 0, 0);
        }
    }
}

void PluginController::applyResultOnUiThread(const WorkResult& result) {
    if (showInStatusBar_) {
        updateStatusBar(result);
    }

    if (panel_.hwnd()) {
        PanelDisplayState state;
        state.isSelection = result.isSelection;
        state.hasError = result.hasError;
        state.stats = result.stats;
        state.encoding = result.encoding;
        state.errorText = result.errorText;
        panel_.updateDisplay(state);
    }
}

void PluginController::updateStatusBar(const WorkResult& result) {
    if (!nppData_._nppHandle) {
        return;
    }

    std::wstring text;
    if (result.hasError) {
        text = L"Tokens: encoding file missing";
    } else {
        const auto& info = getEncodingInfo(result.encoding);
        const wchar_t* prefix = result.isSelection ? L"Sel: " : L"Tab: ";
        const wchar_t* unit = (result.stats.tokens == 1) ? L" token (" : L" tokens (";
        text = std::wstring(prefix) + formatWithCommas(result.stats.tokens) + unit +
               utf8ToWide(info.shortLabel) + L")";
    }

    SendMessageW(
        nppData_._nppHandle,
        NPPM_SETSTATUSBAR,
        static_cast<WPARAM>(STATUSBAR_DOC_TYPE),
        reinterpret_cast<LPARAM>(text.c_str()));
}

void PluginController::updateMenuChecks() {
    if (!nppData_._nppHandle) {
        return;
    }
    const bool panelOpen = panel_.hwnd() && IsWindowVisible(panel_.hwnd());
    panel_.setVisible(panelOpen);
    SendMessageW(nppData_._nppHandle, NPPM_SETMENUITEMCHECK, static_cast<WPARAM>(gFuncItems[kCmdTogglePanel]._cmdID), panelOpen ? TRUE : FALSE);
    SendMessageW(nppData_._nppHandle, NPPM_SETMENUITEMCHECK, static_cast<WPARAM>(gFuncItems[kCmdToggleStatusBar]._cmdID), showInStatusBar_ ? TRUE : FALSE);
    SendMessageW(nppData_._nppHandle, NPPM_SETMENUITEMCHECK, static_cast<WPARAM>(gFuncItems[kCmdSelectO200k]._cmdID), currentEncoding_ == Encoding::O200K_BASE ? TRUE : FALSE);
    SendMessageW(nppData_._nppHandle, NPPM_SETMENUITEMCHECK, static_cast<WPARAM>(gFuncItems[kCmdSelectCl100k]._cmdID), currentEncoding_ == Encoding::CL100K_BASE ? TRUE : FALSE);
}

void PluginController::ensurePanelCreated() {
    if (panel_.hwnd()) {
        return;
    }
    if (!panel_.create(hInst_, nppData_._nppHandle, currentEncoding_, [this](Encoding enc) {
            setEncoding(enc);
        })) {
        return;
    }

    if (!panelRegistered_) {
        tTbData data{};
        data.hClient = panel_.hwnd();
        data.pszName = L"AI Token Counter";
        data.dlgID = kCmdTogglePanel;
        data.uMask = DWS_DF_CONT_BOTTOM;
        data.hIconTab = nullptr;
        data.pszAddInfo = nullptr;
        data.pszModuleName = L"TokenCount.dll";

        SendMessageW(nppData_._nppHandle, NPPM_DMMREGASDCKDLG, 0, reinterpret_cast<LPARAM>(&data));
        panelRegistered_ = true;
    }
}

void PluginController::cmdTogglePanel() {
    ensurePanelCreated();
    if (!panel_.hwnd()) {
        return;
    }

    if (IsWindowVisible(panel_.hwnd())) {
        SendMessageW(nppData_._nppHandle, NPPM_DMMHIDE, 0, reinterpret_cast<LPARAM>(panel_.hwnd()));
        panel_.setVisible(false);
    } else {
        SendMessageW(nppData_._nppHandle, NPPM_DMMSHOW, 0, reinterpret_cast<LPARAM>(panel_.hwnd()));
        panel_.setVisible(true);
        triggerRecountNow();
    }
    updateMenuChecks();
}

void PluginController::cmdCountNowDialog() {
    std::string utf8;
    bool isSelection = false;
    if (!extractActiveTextUtf8(utf8, isSelection)) {
        return;
    }

    std::string err;
    auto tok = getOrLoadTokenizer(currentEncoding_, err);
    if (!tok) {
        const std::wstring werr = L"Failed to load tokenizer vocabulary:\n\n" + utf8ToWide(err);
        MessageBoxW(nppData_._nppHandle, werr.c_str(), L"AI Token Counter", MB_OK | MB_ICONERROR);
        return;
    }

    const TokenStats stats = tok->analyze(utf8);
    const auto& info = getEncodingInfo(currentEncoding_);

    std::wostringstream oss;
    oss << L"Scope: " << (isSelection ? L"Selected Text" : L"Whole Tab") << L"\n"
        << L"Encoding: " << utf8ToWide(info.displayLabel) << L"\n\n"
        << L"Tokens: " << formatWithCommas(stats.tokens) << L"\n"
        << L"Characters: " << formatWithCommas(stats.characters) << L"\n"
        << L"UTF-8 Bytes: " << formatWithCommas(stats.bytes);

    MessageBoxW(nppData_._nppHandle, oss.str().c_str(), L"AI Token Counter", MB_OK | MB_ICONINFORMATION);
}

void PluginController::cmdToggleStatusBar() {
    showInStatusBar_ = !showInStatusBar_;
    saveSettings();
    updateMenuChecks();
    if (showInStatusBar_) {
        triggerRecountNow();
    }
}

void PluginController::setEncoding(Encoding enc) {
    if (currentEncoding_ == enc) {
        return;
    }
    currentEncoding_ = enc;
    saveSettings();
    updateMenuChecks();
    triggerRecountNow();
}

void PluginController::cmdSelectO200k() {
    setEncoding(Encoding::O200K_BASE);
}

void PluginController::cmdSelectCl100k() {
    setEncoding(Encoding::CL100K_BASE);
}

void PluginController::cmdAbout() {
    const wchar_t* msg =
        L"AI Token Counter for Notepad++\n"
        L"Version 1.0.0\n\n"
        L"Displays exact AI BPE token counts (tiktoken-compatible o200k_base and cl100k_base)\n"
        L"for the selected text, or the entire active tab when nothing is selected.\n\n"
        L"License: MIT";
    MessageBoxW(nppData_._nppHandle, msg, L"About AI Token Counter", MB_OK | MB_ICONINFORMATION);
}

std::filesystem::path PluginController::getPluginDirectory() const {
    wchar_t pathBuf[MAX_PATH]{};
    if (GetModuleFileNameW(hInst_, pathBuf, MAX_PATH) > 0) {
        return std::filesystem::path(pathBuf).parent_path();
    }
    return {};
}

std::filesystem::path PluginController::getConfigFilePath() const {
    wchar_t configDir[MAX_PATH]{};
    if (nppData_._nppHandle &&
        SendMessageW(nppData_._nppHandle, NPPM_GETPLUGINSCONFIGDIR, MAX_PATH, reinterpret_cast<LPARAM>(configDir)) != 0) {
        return std::filesystem::path(configDir) / L"TokenCount.ini";
    }
    return getPluginDirectory() / L"TokenCount.ini";
}

void PluginController::loadSettings() {
    const auto iniPath = getConfigFilePath();
    const int encVal = GetPrivateProfileIntW(L"Settings", L"Encoding", 0, iniPath.c_str());
    currentEncoding_ = (encVal == 1) ? Encoding::CL100K_BASE : Encoding::O200K_BASE;
    showInStatusBar_ = (GetPrivateProfileIntW(L"Settings", L"ShowInStatusBar", 1, iniPath.c_str()) != 0);
}

void PluginController::saveSettings() const {
    const auto iniPath = getConfigFilePath();
    WritePrivateProfileStringW(L"Settings", L"Encoding", currentEncoding_ == Encoding::CL100K_BASE ? L"1" : L"0", iniPath.c_str());
    WritePrivateProfileStringW(L"Settings", L"ShowInStatusBar", showInStatusBar_ ? L"1" : L"0", iniPath.c_str());
}

} // namespace tokencount
