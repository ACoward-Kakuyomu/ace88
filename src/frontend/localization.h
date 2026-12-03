#pragma once

#include <format>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace ace88::frontend {

enum class Language { English, Japanese };

enum class Message {
#define ACE88_UI(id, english, japanese) id,
#include "ui_messages.inc"
#undef ACE88_UI
};

Language selectLanguage(std::optional<Language> requested = std::nullopt);
const char* text(Language language, Message message);

template<typename... Args>
std::string formatText(Language language, Message message, const Args&... args)
{
    return std::vformat(text(language, message), std::make_format_args(args...));
}

class UiError : public std::runtime_error {
public:
    explicit UiError(Message message, std::optional<std::string> argument = std::nullopt);
    std::string localized(Language language) const;

private:
    Message message_;
    std::optional<std::string> argument_;
};

std::string errorText(Language language, const std::exception& error);

#ifdef _WIN32
std::wstring utf16(std::string_view value);
#endif

} // namespace ace88::frontend
