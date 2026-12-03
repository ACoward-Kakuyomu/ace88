#include "about_dialog.h"
#include "windows_resources.h"

#include <SDL3/SDL.h>

#define NOMINMAX
#include <windows.h>
#include <winver.h>

#include <cstddef>
#include <stdexcept>
#include <string>
#include <vector>

namespace ace88::frontend {
namespace {

struct AboutText {
    std::wstring title;
    std::wstring details;
};

std::wstring executableDetails(Language language)
{
    std::wstring path(32768, L'\0');
    const auto length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!length || length == path.size()) {
        throw std::runtime_error("Cannot locate the running ace88 executable.");
    }
    const auto size = GetFileVersionInfoSizeW(path.c_str(), nullptr);
    std::vector<std::byte> resource(size);
    if (!size || !GetFileVersionInfoW(path.c_str(), 0, size, resource.data())) {
        throw std::runtime_error("Cannot read the ace88 version resource.");
    }
    const auto read = [&](const wchar_t* field) {
        void* value = nullptr;
        UINT count = 0;
        if (!VerQueryValueW(resource.data(), field, &value, &count) || count <= 1) {
            throw std::runtime_error("The ace88 version resource is incomplete.");
        }
        return std::wstring(static_cast<const wchar_t*>(value), count - 1);
    };
    const auto version = read(L"\\StringFileInfo\\" ACE88_VERSION_STRING_TABLE L"\\FileVersion");
    const auto copyright = read(L"\\StringFileInfo\\" ACE88_VERSION_STRING_TABLE L"\\LegalCopyright");
    return std::vformat(utf16(text(language, Message::Version)), std::make_wformat_args(version)) + L"\r\n" + copyright;
}

INT_PTR CALLBACK aboutDialogProc(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_INITDIALOG) {
        const auto& strings = *reinterpret_cast<const AboutText*>(lParam);
        SetWindowTextW(dialog, strings.title.c_str());
        SetDlgItemTextW(dialog, ACE88_ABOUT_DETAILS_ID, strings.details.c_str());
        return TRUE;
    }
    if (message == WM_CLOSE || (message == WM_COMMAND && (LOWORD(wParam) == IDOK || LOWORD(wParam) == IDCANCEL))) {
        EndDialog(dialog, 0);
        return TRUE;
    }
    return FALSE;
}

} // namespace

void showAbout(SDL_Window* window, Language language)
{
    try {
        const auto owner = static_cast<HWND>(SDL_GetPointerProperty(
            SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
        const AboutText strings{utf16(text(language, Message::About)), executableDetails(language)};
        if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(ACE88_ABOUT_DIALOG_ID), owner,
                            aboutDialogProc, reinterpret_cast<LPARAM>(&strings)) == -1) {
            throw std::runtime_error("Cannot open About ace88.");
        }
    } catch (const std::runtime_error& error) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, text(language, Message::About), error.what(), window);
    }
}

} // namespace ace88::frontend
