#include <windows.h>

#include "PluginController.h"
#include "npp/PluginInterface.h"

BOOL APIENTRY DllMain(HANDLE hModule, DWORD reasonForCall, LPVOID lpReserved) {
    switch (reasonForCall) {
        case DLL_PROCESS_ATTACH:
            DisableThreadLibraryCalls(static_cast<HMODULE>(hModule));
            tokencount::PluginController::instance().onDllAttach(static_cast<HINSTANCE>(hModule));
            break;

        case DLL_PROCESS_DETACH:
            tokencount::PluginController::instance().onDllDetach(lpReserved != nullptr);
            break;

        default:
            break;
    }
    return TRUE;
}

extern "C" {

__declspec(dllexport) void setInfo(NppData notepadPlusData) {
    tokencount::PluginController::instance().setNppData(notepadPlusData);
}

__declspec(dllexport) const wchar_t* getName() {
    return L"AI Token Counter";
}

__declspec(dllexport) FuncItem* getFuncsArray(int* nbF) {
    return tokencount::PluginController::instance().getFuncsArray(nbF);
}

__declspec(dllexport) void beNotified(SCNotification* notifyCode) {
    tokencount::PluginController::instance().beNotified(notifyCode);
}

__declspec(dllexport) LRESULT messageProc(UINT Message, WPARAM wParam, LPARAM lParam) {
    return tokencount::PluginController::instance().messageProc(Message, wParam, lParam);
}

__declspec(dllexport) BOOL isUnicode() {
    return TRUE;
}

} // extern "C"
