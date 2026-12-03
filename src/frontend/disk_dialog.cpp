#include "disk_dialog.h"

#include "sdl_frontend.h"

#include <stdexcept>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <commdlg.h>
#endif

namespace ace88::frontend {
namespace {

std::string utf8(const std::filesystem::path& path)
{
    const auto bytes = path.u8string();
    return {bytes.begin(), bytes.end()};
}

std::filesystem::path chooseFile(SDL_Window* window, Language language, const std::filesystem::path& suggested = {})
{
#ifdef _WIN32
    const bool save = !suggested.empty();
    std::array<wchar_t, 32768> filename{};
    if (suggested.native().size() < filename.size()) {
        suggested.native().copy(filename.data(), suggested.native().size());
    }
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = window ? static_cast<HWND>(SDL_GetPointerProperty(
        SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr)) : nullptr;
    auto filter = utf16(text(language, Message::D88Files));
    filter += L'\0';
    filter += L"*.d88;*.d77";
    filter += L'\0';
    filter += utf16(text(language, Message::AllFiles));
    filter += L'\0';
    filter += L"*.*";
    filter += L'\0';
    dialog.lpstrFilter = filter.c_str();
    dialog.lpstrFile = filename.data();
    dialog.nMaxFile = static_cast<DWORD>(filename.size());
    dialog.lpstrDefExt = L"d88";
    dialog.Flags = OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY |
        (save ? OFN_NOTESTFILECREATE : OFN_FILEMUSTEXIST);
    if (save ? GetSaveFileNameW(&dialog) : GetOpenFileNameW(&dialog)) {
        return filename.data();
    }
    if (CommDlgExtendedError() == 0) {
        return {};
    }
    throw UiError(Message::FileDialogError);
#else
    throw std::runtime_error("Disk file dialogs require Windows");
#endif
}

bool saveDisk(SDL_Window* window, const Machine& machine, unsigned drive, DiskFile& disk, const DiskFile& other,
              Language language)
{
    if (disk.created()) {
        disk.save(machine, drive, other);
        return true;
    }
    auto suggested = disk.path().stem();
    suggested += "-saved.d88";
    const auto destination = chooseFile(window, language, suggested);
    if (destination.empty()) {
        return false;
    }
    disk.saveAs(machine, drive, destination, other);
    return true;
}

} // namespace

int showChoice(SDL_Window* window, const std::string& title, const std::string& text,
               std::span<const SDL_MessageBoxButtonData> buttons)
{
    SDL_MessageBoxData box{SDL_MESSAGEBOX_INFORMATION, window, title.c_str(), text.c_str(),
                          static_cast<int>(buttons.size()), buttons.data(), nullptr};
    int selected = -1;
    requireSdl(SDL_ShowMessageBox(&box, &selected), "Cannot open the selection dialog");
    return selected;
}

bool confirmDiskChanges(SDL_Window* window, const Machine& machine, unsigned drive, std::array<DiskFile, 2>& disks,
                        Language language)
{
    auto& disk = disks[drive];
    const auto& other = disks[1 - drive];
    if (!disk.dirty(machine, drive) && !(disk.shares(other) && other.dirty(machine, 1 - drive))) {
        return true;
    }
    try {
        const SDL_MessageBoxButtonData buttons[]{
            {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, text(language, Message::Cancel)},
            {0, 1, text(language, Message::Discard)},
            {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 2, text(language, disk.created() ? Message::Save : Message::SaveAs)}
        };
        const auto action = showChoice(window, text(language, Message::UnsavedDisk), utf8(disk.path()), buttons);
        return action == 1 || (action == 2 && saveDisk(window, machine, drive, disk, other, language));
    } catch (const std::runtime_error& error) {
        const auto message = errorText(language, error);
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, text(language, Message::DiskError), message.c_str(), window);
        return false;
    }
}

void performDiskAction(SDL_Window* window, Machine& machine, std::array<DiskFile, 2>& disks, DiskAction action,
                       Language language)
{
    const auto drive = action.drive;
    auto& disk = disks[drive];
    const auto& other = disks[1 - drive];
    try {
        switch (action.operation) {
        case DiskOperation::New: {
            if (!disk.configured()) {
                int type = 0;
                if (machine.supports2Hd()) {
                    const SDL_MessageBoxButtonData formats[]{
                        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, -1, text(language, Message::Cancel)},
                        {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 0, "2D"},
                        {0, 1, "2HD"}
                    };
                    type = showChoice(window, text(language, Message::NewDiskTitle),
                                      text(language, Message::ChooseDiskFormat), formats);
                    if (type < 0) {
                        break;
                    }
                }
                const auto path = chooseFile(window, language, "blank.d88");
                if (!path.empty()) {
                    std::array<DiskFile, 2> candidates;
                    candidates[drive] = DiskFile::create(path, type == 1);
                    DiskFile::mountSet(machine, disks, std::move(candidates));
                }
            }
            break;
        }
        case DiskOperation::Open: {
            const auto path = chooseFile(window, language);
            if (!path.empty() && (disk.sameFile(path) || disk.shares(other) ||
                                  confirmDiskChanges(window, machine, drive, disks, language))) {
                std::array<std::filesystem::path, 2> paths;
                paths[drive] = path;
                DiskFile::mountSet(machine, disks, DiskFile::loadSet(paths, {}, drive == 0 && !other.configured()));
            }
            break;
        }
        case DiskOperation::Select:
            if (action.image) {
                disk.select(machine, drive, action.image, other);
            } else {
                disk.deselect(machine, drive);
            }
            break;
        case DiskOperation::Release:
            if (disk.shares(other) || confirmDiskChanges(window, machine, drive, disks, language)) {
                disk.eject(machine, drive);
            }
            break;
        case DiskOperation::Save:
            saveDisk(window, machine, drive, disk, other, language);
            break;
        }
    } catch (const std::runtime_error& error) {
        const auto message = errorText(language, error);
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, text(language, Message::DiskError), message.c_str(), window);
    }
}

} // namespace ace88::frontend
