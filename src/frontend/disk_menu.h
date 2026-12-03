#pragma once

#include "rom_files.h"
#include "localization.h"

#include <SDL3/SDL.h>

#include <optional>
#include <vector>

namespace ace88::frontend {

enum class MenuAction { Reset, V1S, V1H, V2, MHz4, MHz8, Opn, Opna, OpnOpna, OpnaOpna, About,
                        Fullscreen, ExitFullscreen, IntegerScale, FitToScreen };

enum class DiskOperation { New, Open, Select, Release, Save };

struct DiskAction {
    DiskOperation operation;
    unsigned drive;
    unsigned image = 0; // 0 leaves the file assigned and the drive empty.
};

class DiskMenu {
public:
    explicit DiskMenu(SDL_Window* window, Language language = Language::English);
    ~DiskMenu();
    DiskMenu(const DiskMenu&) = delete;
    DiskMenu& operator=(const DiskMenu&) = delete;

    std::optional<MenuAction> takeAction();
    std::optional<DiskAction> takeDiskAction();
    std::optional<Uint64> takeResumeTime();
    void setFullscreen(bool fullscreen);
    void showFullscreenMenu(bool fit);
    void showSettings(const MachineConfig& config);
    void showDisks(const std::array<DiskFile, 2>& disks);

private:
    struct Windows;
#ifdef _WIN32
    std::wstring label(Message message) const { return utf16(text(language_, message)); }
#endif
    Language language_;
    SDL_Window* window_ = nullptr;
    void* bar_ = nullptr;
    std::vector<DiskAction> diskActions_;
    std::optional<MenuAction> pendingAction_;
    std::optional<DiskAction> pendingDiskAction_;
    std::optional<Uint64> resumeTime_;
};

} // namespace ace88::frontend
