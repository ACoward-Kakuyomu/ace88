#include "localization.h"

#include <SDL3/SDL.h>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace ace88::frontend {

Language selectLanguage(std::optional<Language> requested)
{
    if (requested) {
        return *requested;
    }
    int count = 0;
    auto** locales = SDL_GetPreferredLocales(&count);
    auto result = Language::English;
    for (int i = 0; locales && i < count; ++i) {
        const std::string_view language = locales[i]->language;
        if (language == "en" || language == "ja") {
            result = language == "ja" ? Language::Japanese : Language::English;
            break;
        }
    }
    SDL_free(locales);
    return result;
}

#ifdef _WIN32
std::wstring utf16(std::string_view value)
{
    if (value.empty()) {
        return {};
    }
    const auto size = static_cast<int>(value.size());
    const auto length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), size, nullptr, 0);
    if (length == 0) {
        throw std::runtime_error("Invalid UTF-8 UI text");
    }
    std::wstring wide(length, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), size, wide.data(), length);
    return wide;
}
#endif

} // namespace ace88::frontend
