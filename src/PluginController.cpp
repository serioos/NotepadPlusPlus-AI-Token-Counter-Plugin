#include "PluginController.h"

#include <algorithm>
#include <limits>
#include <sstream>
#include <vector>

#include "StringFormat.h"
#include "npp/Docking.h"
#include "version.h"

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

} // namespace

PluginController& PluginController::instance() {
    static PluginController inst;
    return inst;
}

void PluginController::onDllAttach(HINSTANCE hInst) {
    hInst_ = hInst;
    const std::wstring o200kMenu = L"Encoding: " + utf8ToWide(getEncodingInfo(Encoding::O200K_BASE).displayLabel);
    const std::wstring cl100kMenu = L"Encoding: " + utf8ToWide(getEncodingInfo(Encoding::CL100K_BASE).displayLabel);

    initFuncItem(kCmdTogglePanel, L"Toggle Token Panel", &trampolineTogglePanel, false, &gTogglePanelShortcut);
    initFuncItem(kCmdCountNow, L"Count Tokens Now", &trampolineCountNow);
    initFuncItem(kCmdSep1, L"", nullptr);
    initFuncItem(kCmdToggleStatusBar, L"Show in Status Bar", &trampolineToggleStatusBar, true);
    initFuncItem(kCmdSep2, L"", nullptr);
    initFuncItem(kCmdSelectO200k, o200kMenu.c_str(), &trampolineSelectO200k, true);
    initFuncItem(kCmdSelectCl100k, cl100kMenu.c_str(), &trampolineSelectCl100k, false);
    initFuncItem(kCmdSep3, L"", nullptr);
    initFuncItem(kCmdAbout, L"About AI Token Counter...", &trampolineAbout);
}

void PluginController::onDllDetach(bool processTerminating) {
    // Never acquire mutexes, join std::thread, or call User32 DestroyWindow inside DllMain
    // (holds the Windows OS Loader Lock and risks guaranteed deadlock).
    // Full teardown is performed cleanly in NPPN_SHUTDOWN.
    if (processTerminating) {
        return;
    }
    nppReady_ = false;
    hMsgWnd_.store(nullptr, std::memory_order_release);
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
        case NPPN_FILESAVED:
        case NPPN_LANGCHANGED:
        case NPPN_GLOBALMODIFIED:
            if (nppReady_) {
                ++contentRevision_;
                scheduleRecount(kImmediateDelayMs);
            }
            break;

        case NPPN_DARKMODECHANGED:
            if (nppReady_ && panel_.hwnd()) {
                panel_.updateTheme(nppData_._nppHandle);
            }
            break;

        case SCN_UPDATEUI:
            if (nppReady_) {
                if (notifyCode->updated & SC_UPDATE_CONTENT) {
                    ++contentRevision_;
                    scheduleRecount(kDebounceDelayMs);
                } else if (notifyCode->updated & SC_UPDATE_SELECTION) {
                    scheduleRecount(kDebounceDelayMs);
                }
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
    ++contentRevision_;
    scheduleRecount(kImmediateDelayMs);
}

void PluginController::onNppShutdown() {
    nppReady_ = false;
    stopWorker();
    panel_.destroy();
    panelRegistered_ = false;
    destroyMessageWindow();
}

void PluginController::ensureMessageWindow() {
    if (hMsgWnd_.load(std::memory_order_acquire)) {
        return;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &PluginController::messageWndProc;
    wc.hInstance = hInst_;
    wc.lpszClassName = kMsgWindowClass;
    if (RegisterClassExW(&wc) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
        msgClassRegistered_ = true;
    } else {
        return;
    }

    HWND wnd = CreateWindowExW(
        0,
        kMsgWindowClass,
        L"",
        0,
        0, 0, 0, 0,
        HWND_MESSAGE,
        nullptr,
        hInst_,
        this);
    hMsgWnd_.store(wnd, std::memory_order_release);
}

void PluginController::destroyMessageWindow() {
    HWND wnd = hMsgWnd_.exchange(nullptr, std::memory_order_acq_rel);
    if (wnd) {
        KillTimer(wnd, kDebounceTimerId);
        DestroyWindow(wnd);
    }
    if (msgClassRegistered_ && hInst_) {
        UnregisterClassW(kMsgWindowClass, hInst_);
        msgClassRegistered_ = false;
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
    HWND wnd = hMsgWnd_.load(std::memory_order_acquire);
    if (!wnd) {
        return;
    }
    SetTimer(wnd, kDebounceTimerId, delayMs, nullptr);
}

HWND PluginController::getCurrentScintilla() const {
    int currentView = 0;
    SendMessageW(nppData_._nppHandle, NPPM_GETCURRENTSCINTILLA, 0, reinterpret_cast<LPARAM>(&currentView));
    return (currentView == 0) ? nppData_._scintillaMainHandle : nppData_._scintillaSecondHandle;
}

bool PluginController::isCurrentSelectionEmpty(HWND hSci) const {
    return SendMessageA(hSci, SCI_GETSELECTIONEMPTY, 0, 0) != 0;
}

std::string PluginController::convertToUtf8(std::string raw, int codePage) const {
    if (raw.empty() || codePage == SC_CP_UTF8) {
        return raw; // Moves directly with zero extra copy
    }
    if (raw.size() > static_cast<size_t>(std::numeric_limits<int>::max())) {
        return raw;
    }
    const UINT srcCp = (codePage > 0) ? static_cast<UINT>(codePage) : CP_ACP;
    const int srcLen = static_cast<int>(raw.size());
    const int wideLen = MultiByteToWideChar(srcCp, 0, raw.data(), srcLen, nullptr, 0);
    if (wideLen <= 0) {
        return raw;
    }
    std::wstring wide(static_cast<size_t>(wideLen), L'\0');
    MultiByteToWideChar(srcCp, 0, raw.data(), srcLen, wide.data(), wideLen);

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
    const bool selectionEmpty = isCurrentSelectionEmpty(hSci);

    std::string raw;
    if (!selectionEmpty) {
        // SCI_GETSELTEXT handles normal, rectangular, and multiple selections
        const LRESULT selSize = SendMessageA(hSci, SCI_GETSELTEXT, 0, 0);
        if (selSize > 0) {
            raw.resize(static_cast<size_t>(selSize) + 1, '\0');
            const LRESULT written = SendMessageA(hSci, SCI_GETSELTEXT, 0, reinterpret_cast<LPARAM>(raw.data()));
            size_t actualLen = (written > 0) ? static_cast<size_t>(written) : 0;
            // Scintilla 4.x included the terminating NUL in the returned count; Scintilla 5.x does not.
            // Strip at most one trailing NUL only when it matches the extra NUL-inclusive count,
            // preserving any intentional NUL bytes in the selected text.
            if (actualLen == static_cast<size_t>(selSize) + 1 && raw[actualLen - 1] == '\0') {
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
            const LRESULT written = SendMessageA(hSci, SCI_GETTEXT, static_cast<WPARAM>(docLen + 1), reinterpret_cast<LPARAM>(raw.data()));
            const size_t actualLen = (written > 0) ? std::min(static_cast<size_t>(written), static_cast<size_t>(docLen)) : 0;
            raw.resize(actualLen);
        }
    }

    outUtf8 = convertToUtf8(std::move(raw), codePage);
    return true;
}

void PluginController::triggerRecountNow(bool forceRecount, bool showDialog) {
    HWND hSci = getCurrentScintilla();
    if (!hSci || !IsWindow(hSci)) {
        return;
    }

    const LRESULT bufferId = SendMessageW(nppData_._nppHandle, NPPM_GETCURRENTBUFFERID, 0, 0);
    const bool selectionEmpty = isCurrentSelectionEmpty(hSci);

    // Skip redundant full-document copies & recounts when the user merely moves the caret
    // with no active selection and neither the buffer, content, nor encoding has changed.
    if (!forceRecount && !showDialog && hasCountedOnce_ &&
        selectionEmpty && lastCountedSelectionEmpty_ &&
        bufferId == lastBufferId_ &&
        contentRevision_ == lastCountedRevision_ &&
        currentEncoding_ == lastCountedEncoding_) {
        return;
    }

    std::string utf8;
    bool isSelection = false;
    if (!extractActiveTextUtf8(utf8, isSelection)) {
        return;
    }

    lastBufferId_ = bufferId;
    lastCountedRevision_ = contentRevision_;
    lastCountedSelectionEmpty_ = !isSelection;
    lastCountedEncoding_ = currentEncoding_;
    hasCountedOnce_ = true;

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
        pendingWork_.showDialog = showDialog;
        pendingWork_.msgWnd = hMsgWnd_.load(std::memory_order_acquire);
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
        result.showDialog = item.showDialog;

        std::string err;
        auto tok = getOrLoadTokenizer(item.encoding, err);
        if (!tok) {
            result.hasError = true;
            result.errorText = utf8ToWide(err);
        } else {
            const auto shouldCancel = [this, gen = item.generation]() -> bool {
                return generationCounter_.load(std::memory_order_relaxed) != gen;
            };
            if (!tok->analyze(item.utf8Text, result.stats, shouldCancel)) {
                // Superseded by a newer recount request; discard stale work immediately.
                continue;
            }
        }

        {
            std::lock_guard<std::mutex> lock(resultMutex_);
            latestResult_ = result;
        }

        HWND targetWnd = item.msgWnd ? item.msgWnd : hMsgWnd_.load(std::memory_order_acquire);
        if (targetWnd) {
            PostMessageW(targetWnd, kWmTokenResult, 0, 0);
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

    if (result.showDialog) {
        showCountDialog(result);
    }
}

void PluginController::showCountDialog(const WorkResult& result) {
    if (result.hasError) {
        const std::wstring werr = L"Failed to load tokenizer vocabulary:\n\n" + result.errorText;
        MessageBoxW(nppData_._nppHandle, werr.c_str(), L"AI Token Counter", MB_OK | MB_ICONERROR);
        return;
    }

    const auto& info = getEncodingInfo(result.encoding);
    std::wostringstream oss;
    oss << L"Scope: " << (result.isSelection ? L"Selected Text" : L"Whole Tab") << L"\n"
        << L"Encoding: " << utf8ToWide(info.displayLabel) << L"\n\n"
        << L"Tokens: " << formatWithCommas(result.stats.tokens) << L"\n"
        << L"Characters: " << formatWithCommas(result.stats.characters) << L"\n"
        << L"UTF-8 Bytes: " << formatWithCommas(result.stats.bytes);

    MessageBoxW(nppData_._nppHandle, oss.str().c_str(), L"AI Token Counter", MB_OK | MB_ICONINFORMATION);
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

void PluginController::restoreStatusBar() {
    if (!nppData_._nppHandle) {
        return;
    }
    int langType = 0;
    if (SendMessageW(nppData_._nppHandle, NPPM_GETCURRENTLANGTYPE, 0, reinterpret_cast<LPARAM>(&langType)) != 0) {
        SendMessageW(nppData_._nppHandle, NPPM_SETCURRENTLANGTYPE, 0, static_cast<LPARAM>(langType));
    } else {
        SendMessageW(
            nppData_._nppHandle,
            NPPM_SETSTATUSBAR,
            static_cast<WPARAM>(STATUSBAR_DOC_TYPE),
            reinterpret_cast<LPARAM>(L""));
    }
}

void PluginController::updateMenuChecks(bool panelVisibleOverride, bool useOverride) {
    if (!nppData_._nppHandle) {
        return;
    }
    const bool panelOpen = useOverride
        ? panelVisibleOverride
        : (panel_.hwnd() && IsWindowVisible(panel_.hwnd()));
    SendMessageW(nppData_._nppHandle, NPPM_SETMENUITEMCHECK, static_cast<WPARAM>(gFuncItems[kCmdTogglePanel]._cmdID), panelOpen ? TRUE : FALSE);
    SendMessageW(nppData_._nppHandle, NPPM_SETMENUITEMCHECK, static_cast<WPARAM>(gFuncItems[kCmdToggleStatusBar]._cmdID), showInStatusBar_ ? TRUE : FALSE);
    SendMessageW(nppData_._nppHandle, NPPM_SETMENUITEMCHECK, static_cast<WPARAM>(gFuncItems[kCmdSelectO200k]._cmdID), currentEncoding_ == Encoding::O200K_BASE ? TRUE : FALSE);
    SendMessageW(nppData_._nppHandle, NPPM_SETMENUITEMCHECK, static_cast<WPARAM>(gFuncItems[kCmdSelectCl100k]._cmdID), currentEncoding_ == Encoding::CL100K_BASE ? TRUE : FALSE);
}

void PluginController::ensurePanelCreated() {
    if (panel_.hwnd()) {
        return;
    }
    if (!panel_.create(
            hInst_,
            nppData_._nppHandle,
            currentEncoding_,
            [this](Encoding enc) { setEncoding(enc); },
            [this](bool visible) { updateMenuChecks(visible, true); })) {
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
        updateMenuChecks(false, true);
    } else {
        SendMessageW(nppData_._nppHandle, NPPM_DMMSHOW, 0, reinterpret_cast<LPARAM>(panel_.hwnd()));
        updateMenuChecks(true, true);
        triggerRecountNow(true, false);
    }
}

void PluginController::cmdCountNowDialog() {
    ensureMessageWindow();
    startWorker();
    triggerRecountNow(true, true);
}

void PluginController::cmdToggleStatusBar() {
    showInStatusBar_ = !showInStatusBar_;
    saveSettings();
    updateMenuChecks();
    if (showInStatusBar_) {
        triggerRecountNow(true, false);
    } else {
        restoreStatusBar();
    }
}

void PluginController::setEncoding(Encoding enc) {
    if (currentEncoding_ == enc) {
        return;
    }
    currentEncoding_ = enc;
    saveSettings();
    updateMenuChecks();
    triggerRecountNow(true, false);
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
        L"Version " TOKENCOUNT_VERSION_WSTRING L"\n\n"
        L"Displays exact AI BPE token counts (tiktoken-compatible o200k_base and cl100k_base)\n"
        L"for the selected text, or the entire active tab when nothing is selected.\n\n"
        L"License: MIT";
    MessageBoxW(nppData_._nppHandle, msg, L"About AI Token Counter", MB_OK | MB_ICONINFORMATION);
}

std::filesystem::path PluginController::getPluginDirectory() const {
    std::vector<wchar_t> pathBuf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD len = GetModuleFileNameW(hInst_, pathBuf.data(), static_cast<DWORD>(pathBuf.size()));
        if (len == 0) {
            return {};
        }
        if (len < pathBuf.size()) {
            return std::filesystem::path(std::wstring_view(pathBuf.data(), len)).parent_path();
        }
        if (pathBuf.size() >= 32768) {
            return std::filesystem::path(std::wstring_view(pathBuf.data(), len)).parent_path();
        }
        pathBuf.resize(pathBuf.size() * 2, L'\0');
    }
}

std::filesystem::path PluginController::getConfigFilePath() const {
    if (nppData_._nppHandle) {
        const LRESULT reqLen = SendMessageW(nppData_._nppHandle, NPPM_GETPLUGINSCONFIGDIR, 0, 0);
        if (reqLen > 0) {
            std::vector<wchar_t> configDir(static_cast<size_t>(reqLen) + 1, L'\0');
            if (SendMessageW(
                    nppData_._nppHandle,
                    NPPM_GETPLUGINSCONFIGDIR,
                    static_cast<WPARAM>(configDir.size()),
                    reinterpret_cast<LPARAM>(configDir.data())) != 0) {
                return std::filesystem::path(configDir.data()) / L"TokenCount.ini";
            }
        }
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
    std::error_code ec;
    if (iniPath.has_parent_path()) {
        std::filesystem::create_directories(iniPath.parent_path(), ec);
    }
    WritePrivateProfileStringW(L"Settings", L"Encoding", currentEncoding_ == Encoding::CL100K_BASE ? L"1" : L"0", iniPath.c_str());
    WritePrivateProfileStringW(L"Settings", L"ShowInStatusBar", showInStatusBar_ ? L"1" : L"0", iniPath.c_str());
}

} // namespace tokencount
