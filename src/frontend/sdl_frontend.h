#pragma once

#include "audio_resampler.h"
#include "machine.h"

#include <SDL3/SDL.h>

#include <bitset>
#include <memory>

namespace ace88::frontend {

// Report SDL errors at the call that failed.
void requireSdl(bool success, const char* action);

class Display {
public:
    explicit Display(const char* rendererName = nullptr);
    SDL_WindowID windowId() const { return SDL_GetWindowID(window_.get()); }
    void setFullscreenFit(bool fit);
    void invalidateFrameTexture() { texture_.reset(); }
    void draw(const VideoFrame& frame);
    void present();

private:
    std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window_{nullptr, SDL_DestroyWindow};
    std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> renderer_{nullptr, SDL_DestroyRenderer};
    std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)> texture_{nullptr, SDL_DestroyTexture};
    unsigned width_ = 0;
    unsigned height_ = 0;
    SDL_ScaleMode scaleMode_ = SDL_SCALEMODE_NEAREST;
};

class Audio {
public:
    Audio();
    void queue(std::span<const StereoSample> pcm, bool unthrottled = false);
    void reset();

private:
    std::unique_ptr<SDL_AudioStream, decltype(&SDL_DestroyAudioStream)> stream_{nullptr, SDL_DestroyAudioStream};
    std::optional<AudioResampler> resampler_;
    std::vector<StereoSample> converted_;
    bool playing_ = false;
};

class Keyboard {
public:
    // The caller advances the machine to the event tick before delivering it.
    void key(Machine& machine, const SDL_KeyboardEvent& event);
    void releaseAll(Machine& machine);

private:
    std::bitset<SDL_SCANCODE_COUNT> pressed_;
    std::array<std::array<unsigned, 8>, 0x0F> owners_{};
    bool capsLocked_ = false;
};

} // namespace ace88::frontend
