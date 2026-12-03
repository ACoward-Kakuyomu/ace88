#include "sdl_frontend.h"

#include <algorithm>
#include <cstddef>
#include <stdexcept>
#include <string>

namespace ace88::frontend {
namespace {

constexpr int displayWidth = 640;
constexpr int displayHeight = 400;

struct MatrixKey {
    unsigned row, bit;
};

std::optional<MatrixKey> mapKey(SDL_Scancode code)
{
    if (code >= SDL_SCANCODE_A && code <= SDL_SCANCODE_Z) {
        const unsigned index = code - SDL_SCANCODE_A + 1;
        return MatrixKey{2 + index / 8, index % 8};
    }
    if (code >= SDL_SCANCODE_1 && code <= SDL_SCANCODE_0) {
        const unsigned digit = code == SDL_SCANCODE_0 ? 0 : code - SDL_SCANCODE_1 + 1;
        return MatrixKey{6 + digit / 8, digit % 8};
    }
    if (code >= SDL_SCANCODE_KP_1 && code <= SDL_SCANCODE_KP_0) {
        const unsigned digit = code == SDL_SCANCODE_KP_0 ? 0 : code - SDL_SCANCODE_KP_1 + 1;
        return MatrixKey{digit / 8, digit % 8};
    }
    if (code >= SDL_SCANCODE_F1 && code <= SDL_SCANCODE_F10) {
        const unsigned index = code - SDL_SCANCODE_F1;
        return index < 5 ? MatrixKey{9, index + 1} : MatrixKey{0x0C, index - 5};
    }
    switch (code) {
    case SDL_SCANCODE_KP_MULTIPLY: return MatrixKey{1, 2};
    case SDL_SCANCODE_KP_PLUS: return MatrixKey{1, 3};
    case SDL_SCANCODE_KP_EQUALS: return MatrixKey{1, 4};
    case SDL_SCANCODE_KP_PERIOD: return MatrixKey{1, 5};
    case SDL_SCANCODE_KP_COMMA: return MatrixKey{1, 6};
    case SDL_SCANCODE_GRAVE: return MatrixKey{2, 0}; // @
    case SDL_SCANCODE_LEFTBRACKET: return MatrixKey{5, 3};
    case SDL_SCANCODE_BACKSLASH:
    case SDL_SCANCODE_INTERNATIONAL3: return MatrixKey{5, 4}; // Yen/backslash
    case SDL_SCANCODE_RIGHTBRACKET: return MatrixKey{5, 5};
    case SDL_SCANCODE_EQUALS: return MatrixKey{5, 6}; // ^
    case SDL_SCANCODE_MINUS: return MatrixKey{5, 7};
    case SDL_SCANCODE_APOSTROPHE: return MatrixKey{7, 2}; // :
    case SDL_SCANCODE_SEMICOLON: return MatrixKey{7, 3};
    case SDL_SCANCODE_COMMA: return MatrixKey{7, 4};
    case SDL_SCANCODE_PERIOD: return MatrixKey{7, 5};
    case SDL_SCANCODE_SLASH: return MatrixKey{7, 6};
    case SDL_SCANCODE_INTERNATIONAL1: return MatrixKey{7, 7}; // _
    case SDL_SCANCODE_HOME: return MatrixKey{8, 0};
    case SDL_SCANCODE_UP: return MatrixKey{8, 1};
    case SDL_SCANCODE_RIGHT: return MatrixKey{8, 2};
    case SDL_SCANCODE_LALT:
    case SDL_SCANCODE_RALT: return MatrixKey{8, 4}; // GRAPH
    case SDL_SCANCODE_INTERNATIONAL2: return MatrixKey{8, 5}; // Kana
    case SDL_SCANCODE_LCTRL:
    case SDL_SCANCODE_RCTRL: return MatrixKey{8, 7};
    case SDL_SCANCODE_PAUSE: return MatrixKey{9, 0}; // STOP
    case SDL_SCANCODE_SPACE: return MatrixKey{9, 6};
    case SDL_SCANCODE_ESCAPE: return MatrixKey{9, 7};
    case SDL_SCANCODE_TAB: return MatrixKey{0x0A, 0};
    case SDL_SCANCODE_DOWN: return MatrixKey{0x0A, 1};
    case SDL_SCANCODE_LEFT: return MatrixKey{0x0A, 2};
    case SDL_SCANCODE_F11: return MatrixKey{0x0A, 3}; // HELP
    case SDL_SCANCODE_PRINTSCREEN: return MatrixKey{0x0A, 4};
    case SDL_SCANCODE_KP_MINUS: return MatrixKey{0x0A, 5};
    case SDL_SCANCODE_KP_DIVIDE: return MatrixKey{0x0A, 6};
    case SDL_SCANCODE_CAPSLOCK: return MatrixKey{0x0A, 7};
    case SDL_SCANCODE_PAGEUP: return MatrixKey{0x0B, 0};
    case SDL_SCANCODE_PAGEDOWN: return MatrixKey{0x0B, 1};
    case SDL_SCANCODE_BACKSPACE: return MatrixKey{0x0C, 5};
    case SDL_SCANCODE_INSERT: return MatrixKey{0x0C, 6};
    case SDL_SCANCODE_DELETE: return MatrixKey{0x0C, 7};
    case SDL_SCANCODE_INTERNATIONAL4: return MatrixKey{0x0D, 0}; // Conversion
    case SDL_SCANCODE_INTERNATIONAL5: return MatrixKey{0x0D, 1}; // Decision
    case SDL_SCANCODE_RETURN: return MatrixKey{0x0E, 0};
    case SDL_SCANCODE_KP_ENTER: return MatrixKey{0x0E, 1};
    case SDL_SCANCODE_LSHIFT: return MatrixKey{0x0E, 2};
    case SDL_SCANCODE_RSHIFT: return MatrixKey{0x0E, 3};
    default: return std::nullopt;
    }
}

} // namespace

void requireSdl(bool success, const char* action)
{
    if (!success) {
        throw std::runtime_error(std::string(action) + ": " + SDL_GetError());
    }
}

Display::Display(const char* rendererName)
{
    window_.reset(SDL_CreateWindow("ace88", 960, 600,
                                  SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY));
    requireSdl(bool(window_), "Cannot create window");
    renderer_.reset(SDL_CreateRenderer(window_.get(), rendererName));
    requireSdl(bool(renderer_), "Cannot create renderer");
    requireSdl(SDL_SetRenderLogicalPresentation(renderer_.get(), displayWidth, displayHeight,
                                                  SDL_LOGICAL_PRESENTATION_LETTERBOX),
               "Cannot set logical display size");
    requireSdl(SDL_SetRenderDrawColor(renderer_.get(), 0, 0, 0, 255), "Cannot set background");
}

void Display::setFullscreenFit(bool fit)
{
    const bool fullscreen = (SDL_GetWindowFlags(window_.get()) & SDL_WINDOW_FULLSCREEN) != 0;
    const auto presentation = fullscreen && !fit ? SDL_LOGICAL_PRESENTATION_INTEGER_SCALE :
                                                   SDL_LOGICAL_PRESENTATION_LETTERBOX;
    requireSdl(SDL_SetRenderLogicalPresentation(renderer_.get(), displayWidth, displayHeight, presentation),
               "Cannot set display scaling");
    scaleMode_ = fullscreen && fit ? SDL_SCALEMODE_PIXELART : SDL_SCALEMODE_NEAREST;
    if (texture_) {
        requireSdl(SDL_SetTextureScaleMode(texture_.get(), scaleMode_), "Cannot set frame scaling");
    }
}

void Display::draw(const VideoFrame& frame)
{
    requireSdl(SDL_RenderClear(renderer_.get()), "Cannot clear frame");
    if (frame.pixels.empty()) {
        return;
    }
    if (!texture_ || frame.width != width_ || frame.height != height_) {
        texture_.reset(SDL_CreateTexture(renderer_.get(), SDL_PIXELFORMAT_XRGB8888,
                                         SDL_TEXTUREACCESS_STREAMING, frame.width, frame.height));
        requireSdl(bool(texture_), "Cannot create frame texture");
        requireSdl(SDL_SetTextureScaleMode(texture_.get(), scaleMode_),
                   "Cannot set frame scaling");
        width_ = frame.width;
        height_ = frame.height;
    }
    requireSdl(SDL_UpdateTexture(texture_.get(), nullptr, frame.pixels.data(),
                                static_cast<int>(frame.width * sizeof(frame.pixels[0]))),
               "Cannot upload frame");
    requireSdl(SDL_RenderTexture(renderer_.get(), texture_.get(), nullptr, nullptr),
               "Cannot draw frame");
}

void Display::present()
{
    requireSdl(SDL_RenderPresent(renderer_.get()), "Cannot present frame");
}

Audio::Audio()
{
    static_assert(sizeof(StereoSample) == 4 && offsetof(StereoSample, right) == 2);
    stream_.reset(SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, nullptr,
                                            nullptr, nullptr));
    requireSdl(bool(stream_), "Cannot open playback stream");
}

void Audio::queue(std::span<const StereoSample> pcm, bool unthrottled)
{
    SDL_AudioSpec device{};
    requireSdl(SDL_GetAudioStreamFormat(stream_.get(), nullptr, &device), "Cannot query playback format");
    if (!resampler_ || resampler_->outputRate() != device.freq) {
        if (resampler_) {
            reset();
        }
        const SDL_AudioSpec input{SDL_AUDIO_S16, 2, device.freq};
        requireSdl(SDL_SetAudioStreamFormat(stream_.get(), &input, nullptr), "Cannot set playback format");
        resampler_.emplace(device.freq);
    }
    if (!unthrottled) {
        resampler_->convert(pcm, converted_);
    }

    constexpr int frameBytes = sizeof(StereoSample);
    auto maximumFrames = std::int64_t(device.freq) * 120 / 1000;
    std::int64_t initialFrames = device.freq / 20;
    if (unthrottled) {
        SDL_AudioSpec playback{};
        int periodFrames = 0;
        requireSdl(SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(stream_.get()),
                                           &playback, &periodFrames),
                   "Cannot query playback buffer size");
        if (periodFrames <= 0 || playback.freq <= 0) {
            throw std::runtime_error("Invalid playback buffer size");
        }
        maximumFrames = std::max<std::int64_t>(1, std::int64_t(periodFrames) * device.freq / playback.freq);
        initialFrames = maximumFrames;
    }
    const auto queued = SDL_GetAudioStreamQueued(stream_.get());
    requireSdl(queued >= 0, "Cannot query playback queue");
    const auto queuedFrames = queued / frameBytes;
    const auto capacity = std::max(std::int64_t{0}, maximumFrames - queuedFrames);
    if (unthrottled) {
        resampler_->convert(pcm, converted_, static_cast<std::size_t>(capacity));
    }
    const auto frames = static_cast<int>(std::min(static_cast<std::size_t>(capacity), converted_.size()));
    if (frames != 0) {
        requireSdl(SDL_PutAudioStreamData(stream_.get(), converted_.data(), frames * frameBytes),
                   "Cannot queue PCM");
    }
    if (!playing_ && queuedFrames + frames >= initialFrames) {
        requireSdl(SDL_ResumeAudioStreamDevice(stream_.get()), "Cannot start playback");
        playing_ = true;
    }
}

void Audio::reset()
{
    requireSdl(SDL_PauseAudioStreamDevice(stream_.get()), "Cannot pause playback");
    requireSdl(SDL_ClearAudioStream(stream_.get()), "Cannot clear PCM");
    if (resampler_) {
        resampler_->reset();
    }
    playing_ = false;
}

void Keyboard::key(Machine& machine, const SDL_KeyboardEvent& event)
{
    const auto target = mapKey(event.scancode);
    if (!target || event.repeat || pressed_[event.scancode] == event.down) {
        return;
    }
    pressed_.set(event.scancode, event.down);
    if (event.scancode == SDL_SCANCODE_CAPSLOCK) {
        if (event.down) {
            capsLocked_ = !capsLocked_;
            machine.setKey(machine.now(), target->row, target->bit, capsLocked_);
        }
        return;
    }
    auto& count = owners_[target->row][target->bit];
    if (event.down ? count++ == 0 : --count == 0) {
        machine.setKey(machine.now(), target->row, target->bit, event.down);
    }
}

void Keyboard::releaseAll(Machine& machine)
{
    for (unsigned row = 0; row < owners_.size(); ++row) {
        for (unsigned bit = 0; bit < owners_[row].size(); ++bit) {
            if (owners_[row][bit]) {
                machine.setKey(machine.now(), row, bit, false);
                owners_[row][bit] = 0;
            }
        }
    }
    pressed_.reset();
}

} // namespace ace88::frontend
