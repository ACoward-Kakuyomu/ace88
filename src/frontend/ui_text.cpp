#include "localization.h"

#include <utility>

namespace ace88::frontend {
namespace {

constexpr const char* messages[][2]{
#define ACE88_UI(id, english, japanese) {english, japanese},
#include "ui_messages.inc"
#undef ACE88_UI
};

} // namespace

const char* text(Language language, Message message)
{
    return messages[static_cast<unsigned>(message)][language == Language::Japanese ? 1 : 0];
}

UiError::UiError(Message message, std::optional<std::string> argument)
    : std::runtime_error(argument ? formatText(Language::English, message, *argument) : text(Language::English, message)),
      message_(message), argument_(std::move(argument))
{}

std::string UiError::localized(Language language) const
{
    return argument_ ? formatText(language, message_, *argument_) : text(language, message_);
}

std::string errorText(Language language, const std::exception& error)
{
    const auto* localized = dynamic_cast<const UiError*>(&error);
    return localized ? localized->localized(language) : error.what();
}

} // namespace ace88::frontend
