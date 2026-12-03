#pragma once

#include "disk_menu.h"

#include <SDL3/SDL.h>

namespace ace88::frontend {

int showChoice(SDL_Window* window, const std::string& title, const std::string& text,
               std::span<const SDL_MessageBoxButtonData> buttons);
void performDiskAction(SDL_Window* window, Machine& machine, std::array<DiskFile, 2>& disks, DiskAction action,
                       Language language);
bool confirmDiskChanges(SDL_Window* window, const Machine& machine, unsigned drive, std::array<DiskFile, 2>& disks,
                        Language language);

} // namespace ace88::frontend
