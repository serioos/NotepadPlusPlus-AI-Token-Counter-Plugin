#pragma once

#include <windows.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "BpeTokenizer.h"
#include "TokenPanel.h"
#include "npp/PluginInterface.h"

namespace tokencount {

class PluginController {
public:
    static PluginController& instance();

    void onDllAttach(HINSTANCE hInst);
    void onDllDetach();

    void setNppData(NppData data);
    FuncItem* getFuncsArray(int* nbF);
    void beNotified(SCNotification* notifyCode);
    LRESULT messageProc(UINT message, WPARAM wParam, LPARAM lParam);

    // Menu command handlers
    void cmdTogglePanel();
    void cmdCountNowDialog();
    void cmdToggleStatusBar();
    void cmdSelectO200k();
    void cmdSelectCl100k();
    void cmdAbout();

private:
    struct WorkItem {
        uint64_t generation = 0;
        Encoding encoding = Encoding::O200K_BASE;
        bool isSelection = false;
        std::string utf8Text;
    };

    struct WorkResult {
        uint64_t generation = 0;
        Encoding encoding = Encoding::O200K_BASE;
        bool isSelection = false;
        bool hasError = false;
        TokenStats stats{};
        std::wstring errorText;
    };

    PluginController() = default;
    ~PluginController() = default;

    void onNppReady();
    void onNppShutdown();
    void scheduleRecount(UINT delayMs);
    void triggerRecountNow();

    HWND getCurrentScintilla() const;
    bool extractActiveTextUtf8(std::string& outUtf8, bool& outIsSelection) const;
    std::string convertToUtf8(const std::string& raw, int codePage) const;

    void ensureMessageWindow();
    void destroyMessageWindow();
    static LRESULT CALLBACK messageWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    void startWorker();
    void stopWorker();
    void workerLoop();
    std::shared_ptr<BpeTokenizer> getOrLoadTokenizer(Encoding enc, std::string& errorOut);

    void applyResultOnUiThread(const WorkResult& result);
    void updateStatusBar(const WorkResult& result);
    void updateMenuChecks();
    void ensurePanelCreated();
    void setEncoding(Encoding enc);

    std::filesystem::path getPluginDirectory() const;
    std::filesystem::path getConfigFilePath() const;
    void loadSettings();
    void saveSettings() const;

    HINSTANCE hInst_ = nullptr;
    NppData nppData_{};
    HWND hMsgWnd_ = nullptr;

    Encoding currentEncoding_ = Encoding::O200K_BASE;
    bool showInStatusBar_ = true;
    bool nppReady_ = false;
    bool panelRegistered_ = false;

    TokenPanel panel_;
    std::mutex tokenizerMutex_;
    std::shared_ptr<BpeTokenizer> tokenizers_[2];

    // Background worker synchronization
    std::thread workerThread_;
    std::mutex workMutex_;
    std::condition_variable workCv_;
    bool stopWorker_ = false;
    bool hasPendingWork_ = false;
    WorkItem pendingWork_{};

    std::mutex resultMutex_;
    WorkResult latestResult_{};
    std::atomic<uint64_t> generationCounter_{0};
};

} // namespace tokencount
