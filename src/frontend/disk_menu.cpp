#include "disk_menu.h"
#include "sdl_frontend.h"

#include <utility>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <ime.h>

#include <memory>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#endif

namespace ace88::frontend {

#ifdef _WIN32
struct DiskMenu::Windows {
    static constexpr UINT firstDiskCommand = 1024;
    static constexpr UINT reset = 504;
    static constexpr UINT v1s = 505;
    static constexpr UINT v1h = 506;
    static constexpr UINT v2 = 507;
    static constexpr UINT mhz4 = 508;
    static constexpr UINT mhz8 = 509;
    static constexpr UINT opn = 510;
    static constexpr UINT opna = 511;
    static constexpr UINT opnOpna = 512;
    static constexpr UINT opnaOpna = 513;
    static constexpr UINT about = 514;
    static constexpr UINT fullscreen = 515;
    static constexpr UINT exitFullscreen = 516;
    static constexpr UINT integerScale = 517;
    static constexpr UINT fitToScreen = 518;
    static constexpr UINT_PTR subclass = 1;
    using MenuHandle = std::unique_ptr<std::remove_pointer_t<HMENU>, decltype(&DestroyMenu)>;
    static constexpr Message menuLabels[]{Message::MenuDisk, Message::MenuSystem, Message::MenuView, Message::MenuHelp};

    static bool notifyByPosition(HMENU menu)
    {
        MENUINFO info{};
        info.cbSize = sizeof(info);
        info.fMask = MIM_STYLE;
        info.dwStyle = MNS_NOTIFYBYPOS;
        return SetMenuInfo(menu, &info) != 0;
    }

    static HWND handle(SDL_Window* window)
    {
        return static_cast<HWND>(SDL_GetPointerProperty(
            SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    }

    static bool select(DiskMenu& menu, UINT id)
    {
        if (id >= firstDiskCommand && id - firstDiskCommand < menu.diskActions_.size()) {
            menu.pendingDiskAction_ = menu.diskActions_[id - firstDiskCommand];
            return true;
        }
        switch (id) {
        case reset: menu.pendingAction_ = MenuAction::Reset; return true;
        case v1s: menu.pendingAction_ = MenuAction::V1S; return true;
        case v1h: menu.pendingAction_ = MenuAction::V1H; return true;
        case v2: menu.pendingAction_ = MenuAction::V2; return true;
        case mhz4: menu.pendingAction_ = MenuAction::MHz4; return true;
        case mhz8: menu.pendingAction_ = MenuAction::MHz8; return true;
        case opn: menu.pendingAction_ = MenuAction::Opn; return true;
        case opna: menu.pendingAction_ = MenuAction::Opna; return true;
        case opnOpna: menu.pendingAction_ = MenuAction::OpnOpna; return true;
        case opnaOpna: menu.pendingAction_ = MenuAction::OpnaOpna; return true;
        case about: menu.pendingAction_ = MenuAction::About; return true;
        case fullscreen: menu.pendingAction_ = MenuAction::Fullscreen; return true;
        case exitFullscreen: menu.pendingAction_ = MenuAction::ExitFullscreen; return true;
        case integerScale: menu.pendingAction_ = MenuAction::IntegerScale; return true;
        case fitToScreen: menu.pendingAction_ = MenuAction::FitToScreen; return true;
        }
        return false;
    }

    static LRESULT CALLBACK message(HWND window, UINT kind, WPARAM wParam, LPARAM lParam,
                                    UINT_PTR, DWORD_PTR context)
    {
        auto& menu = *reinterpret_cast<DiskMenu*>(context);
        if (kind == WM_MENUCOMMAND) {
            const auto source = reinterpret_cast<HMENU>(lParam);
            const auto position = static_cast<UINT>(wParam);
            if ((GetMenuState(source, position, MF_BYPOSITION) & MF_SEPARATOR) ||
                select(menu, GetMenuItemID(source, static_cast<int>(position)))) {
                return 0;
            }
        } else if (kind == WM_SYSCOMMAND && (wParam & 0xFFF0) == SC_KEYMENU) {
            return 0; // Alt and F10 belong to the guest; mouse menu activation still works.
        } else if (kind == WM_EXITMENULOOP && !wParam) {
            menu.resumeTime_ = SDL_GetTicksNS();
        } else if ((kind == WM_KEYDOWN || kind == WM_SYSKEYDOWN) &&
                   wParam == VK_DBE_ALPHANUMERIC && (lParam & 0x01ff0000) == 0x003a0000) {
            // The alphanumeric notification for the Caps Lock scan code has no matching key-up.
            constexpr LPARAM capsPress = 0x003a0001;
            constexpr LPARAM capsRelease = capsPress | 0xc0000000;
            DefSubclassProc(window, WM_KEYDOWN, VK_CAPITAL, capsPress);
            return DefSubclassProc(window, WM_KEYUP, VK_CAPITAL, capsRelease);
        }
        return DefSubclassProc(window, kind, wParam, lParam);
    }
};
#endif

DiskMenu::DiskMenu(SDL_Window* window, Language language) : language_(language)
{
#ifdef _WIN32
    const auto hwnd = Windows::handle(window);
    if (!hwnd) {
        return; // SDL's dummy video driver has no native window.
    }

    using MenuHandle = Windows::MenuHandle;
    MenuHandle bar(CreateMenu(), DestroyMenu);
    MenuHandle disk(CreatePopupMenu(), DestroyMenu);
    MenuHandle system(CreatePopupMenu(), DestroyMenu);
    MenuHandle mode(CreatePopupMenu(), DestroyMenu);
    MenuHandle clock(CreatePopupMenu(), DestroyMenu);
    MenuHandle sound(CreatePopupMenu(), DestroyMenu);
    // Windows chooses the notification type from the menu bar, including for nested items.
    if (!bar || !disk || !system || !Windows::notifyByPosition(bar.get())) {
        throw std::runtime_error("Cannot create the Windows menu bar");
    }
    for (const unsigned number : {1U, 2U}) {
        MenuHandle drive(CreatePopupMenu(), DestroyMenu);
        if (!drive ||
            !AppendMenuW(disk.get(), MF_POPUP, reinterpret_cast<UINT_PTR>(drive.get()),
                         utf16(formatText(language_, Message::Drive, number)).c_str())) {
            throw std::runtime_error("Cannot create the Windows drive menu");
        }
        drive.release();
    }
    if (!AppendMenuW(bar.get(), MF_POPUP, reinterpret_cast<UINT_PTR>(disk.get()), label(Windows::menuLabels[0]).c_str())) {
        throw std::runtime_error("Cannot create the Windows disk menu");
    }
    disk.release(); // The menu bar now owns the submenu.
    if (!mode || !clock || !sound ||
        !AppendMenuW(system.get(), MF_STRING, Windows::reset, label(Message::Reset).c_str()) ||
        !AppendMenuW(mode.get(), MF_STRING, Windows::v1s, L"V1S") ||
        !AppendMenuW(mode.get(), MF_STRING, Windows::v1h, L"V1H") ||
        !AppendMenuW(mode.get(), MF_STRING, Windows::v2, L"V2") ||
        !AppendMenuW(clock.get(), MF_STRING, Windows::mhz4, L"4 MHz") ||
        !AppendMenuW(clock.get(), MF_STRING, Windows::mhz8, L"8 MHz") ||
        !AppendMenuW(sound.get(), MF_STRING, Windows::opn, L"OPN") ||
        !AppendMenuW(sound.get(), MF_STRING, Windows::opna, L"OPNA") ||
        !AppendMenuW(sound.get(), MF_STRING, Windows::opnOpna, L"OPN + OPNA") ||
        !AppendMenuW(sound.get(), MF_STRING, Windows::opnaOpna, L"OPNA + OPNA") ||
        !AppendMenuW(system.get(), MF_POPUP, reinterpret_cast<UINT_PTR>(mode.get()), label(Message::Mode).c_str())) {
        throw std::runtime_error("Cannot create the Windows system menu");
    }
    mode.release();
    if (!AppendMenuW(system.get(), MF_POPUP, reinterpret_cast<UINT_PTR>(clock.get()), label(Message::Clock).c_str())) {
        throw std::runtime_error("Cannot create the Windows system menu");
    }
    clock.release();
    if (!AppendMenuW(system.get(), MF_POPUP, reinterpret_cast<UINT_PTR>(sound.get()), label(Message::Sound).c_str())) {
        throw std::runtime_error("Cannot create the Windows system menu");
    }
    sound.release();
    if (!AppendMenuW(bar.get(), MF_POPUP, reinterpret_cast<UINT_PTR>(system.get()), label(Windows::menuLabels[1]).c_str())) {
        throw std::runtime_error("Cannot create the Windows system menu");
    }
    system.release();
    MenuHandle view(CreatePopupMenu(), DestroyMenu);
    if (!view ||
        !AppendMenuW(view.get(), MF_STRING, Windows::fullscreen, label(Message::Fullscreen).c_str()) ||
        !AppendMenuW(bar.get(), MF_POPUP, reinterpret_cast<UINT_PTR>(view.get()), label(Windows::menuLabels[2]).c_str())) {
        throw std::runtime_error("Cannot create the Windows view menu");
    }
    view.release();
    MenuHandle help(CreatePopupMenu(), DestroyMenu);
    if (!help ||
        !AppendMenuW(help.get(), MF_STRING, Windows::about, label(Message::About).c_str()) ||
        !AppendMenuW(bar.get(), MF_POPUP, reinterpret_cast<UINT_PTR>(help.get()), label(Windows::menuLabels[3]).c_str())) {
        throw std::runtime_error("Cannot create the Windows help menu");
    }
    help.release();

    RECT client{}, outer{}, resized{};
    if (!GetClientRect(hwnd, &client) || !GetWindowRect(hwnd, &outer) || !SetMenu(hwnd, bar.get())) {
        throw std::runtime_error("Cannot attach the Windows disk menu");
    }
    if (!GetClientRect(hwnd, &resized) ||
        !SetWindowPos(hwnd, nullptr, 0, 0,
                      outer.right - outer.left + client.right - resized.right,
                      outer.bottom - outer.top + client.bottom - resized.bottom,
                      SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) ||
        !SetWindowSubclass(hwnd, Windows::message, Windows::subclass, reinterpret_cast<DWORD_PTR>(this))) {
        SetMenu(hwnd, nullptr);
        throw std::runtime_error("Cannot connect the Windows disk menu");
    }
    bar_ = bar.release();
    window_ = window;
#else
    static_cast<void>(window);
#endif
}

DiskMenu::~DiskMenu()
{
#ifdef _WIN32
    if (window_) {
        const auto hwnd = Windows::handle(window_);
        RemoveWindowSubclass(hwnd, Windows::message, Windows::subclass);
        SetMenu(hwnd, nullptr);
        DestroyMenu(static_cast<HMENU>(bar_));
    }
#endif
}

void DiskMenu::setFullscreen(bool fullscreen)
{
#ifdef _WIN32
    const auto hwnd = Windows::handle(window_);
    const auto bar = static_cast<HMENU>(bar_);
    if (!fullscreen && !SetMenu(hwnd, bar)) {
        throw std::runtime_error("Cannot restore the Windows menu bar");
    }
    if (!SDL_SetWindowFullscreen(window_, fullscreen)) {
        if (!fullscreen) {
            SetMenu(hwnd, nullptr);
        }
        requireSdl(false, "Cannot switch fullscreen mode");
    }
    if (fullscreen && !SetMenu(hwnd, nullptr)) {
        SDL_SetWindowFullscreen(window_, false);
        throw std::runtime_error("Cannot hide the Windows menu bar");
    }
    requireSdl(SDL_SyncWindow(window_), "Cannot synchronize fullscreen mode");
#else
    static_cast<void>(fullscreen);
#endif
}

void DiskMenu::showFullscreenMenu(bool fit)
{
#ifdef _WIN32
    const auto hwnd = Windows::handle(window_);
    const auto bar = static_cast<HMENU>(bar_);
    Windows::MenuHandle popup(CreatePopupMenu(), DestroyMenu);
    POINT cursor{};
    if (!popup || !GetCursorPos(&cursor) ||
        !AppendMenuW(popup.get(), MF_STRING, Windows::exitFullscreen, label(Message::ExitFullscreen).c_str()) ||
        !AppendMenuW(popup.get(), MF_SEPARATOR, 0, nullptr) ||
        !AppendMenuW(popup.get(), MF_STRING, Windows::integerScale, label(Message::IntegerScale).c_str()) ||
        !AppendMenuW(popup.get(), MF_STRING, Windows::fitToScreen, label(Message::FitToScreen).c_str()) ||
        !AppendMenuW(popup.get(), MF_SEPARATOR, 0, nullptr) ||
        !CheckMenuRadioItem(popup.get(), Windows::integerScale, Windows::fitToScreen,
                            fit ? Windows::fitToScreen : Windows::integerScale, MF_BYCOMMAND)) {
        throw std::runtime_error("Cannot create the fullscreen menu");
    }
    constexpr int groups[]{0, 1, 3};
    constexpr int groupCount = static_cast<int>(std::size(groups));
    const int firstGroup = GetMenuItemCount(popup.get());
    int attached = 0;
    for (const int index : groups) {
        const auto submenu = GetSubMenu(bar, index);
        if (!AppendMenuW(popup.get(), MF_POPUP, reinterpret_cast<UINT_PTR>(submenu), label(Windows::menuLabels[index]).c_str())) {
            break;
        }
        ++attached;
    }
    const auto selected = attached == groupCount ?
        TrackPopupMenuEx(popup.get(), TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY,
                         cursor.x, cursor.y, hwnd, nullptr) : 0;
    // RemoveMenu leaves the shared submenus owned by the windowed menu bar intact.
    for (int i = attached; i > 0; --i) {
        RemoveMenu(popup.get(), firstGroup + i - 1, MF_BYPOSITION);
    }
    if (attached != groupCount) {
        throw std::runtime_error("Cannot attach fullscreen submenus");
    }
    Windows::select(*this, static_cast<UINT>(selected));
#else
    static_cast<void>(fit);
#endif
}

void DiskMenu::showSettings(const MachineConfig& config)
{
#ifdef _WIN32
    if (window_) {
        const auto system = GetSubMenu(static_cast<HMENU>(bar_), 1);
        const auto selectedMode = config.mode == BasicMode::V1S ? Windows::v1s :
            config.mode == BasicMode::V1H ? Windows::v1h : Windows::v2;
        CheckMenuRadioItem(GetSubMenu(system, 1), Windows::v1s, Windows::v2, selectedMode, MF_BYCOMMAND);
        CheckMenuRadioItem(GetSubMenu(system, 2), Windows::mhz4, Windows::mhz8,
                           config.clock == CpuClock::MHz4 ? Windows::mhz4 : Windows::mhz8, MF_BYCOMMAND);
        UINT selectedSound = Windows::opna;
        switch (config.sound) {
        case SoundConfig::Opn: selectedSound = Windows::opn; break;
        case SoundConfig::Opna: break;
        case SoundConfig::OpnOpna: selectedSound = Windows::opnOpna; break;
        case SoundConfig::OpnaOpna: selectedSound = Windows::opnaOpna; break;
        }
        CheckMenuRadioItem(GetSubMenu(system, 3), Windows::opn, Windows::opnaOpna, selectedSound, MF_BYCOMMAND);
    }
#else
    static_cast<void>(config);
#endif
}

std::optional<MenuAction> DiskMenu::takeAction()
{
    return std::exchange(pendingAction_, std::nullopt);
}

std::optional<DiskAction> DiskMenu::takeDiskAction()
{
    return std::exchange(pendingDiskAction_, std::nullopt);
}

void DiskMenu::showDisks(const std::array<DiskFile, 2>& disks)
{
#ifdef _WIN32
    if (!window_) {
        return;
    }
    const auto diskMenu = GetSubMenu(static_cast<HMENU>(bar_), 0);
    diskActions_.clear();
    for (unsigned drive = 0; drive < disks.size(); ++drive) {
        const auto submenu = GetSubMenu(diskMenu, drive);
        const auto& disk = disks[drive];
        const auto& other = disks[1 - drive];
        for (int i = GetMenuItemCount(submenu) - 1; i >= 0; --i) {
            DeleteMenu(submenu, i, MF_BYPOSITION);
        }
        const auto append = [&](UINT id, const wchar_t* name, UINT flags = MF_STRING) {
            if (!AppendMenuW(submenu, flags, id, name)) {
                throw std::runtime_error("Cannot update the Windows drive menu");
            }
        };
        const auto action = [&](DiskOperation operation, const wchar_t* label, unsigned image = 0,
                                UINT flags = MF_STRING) {
            const auto id = Windows::firstDiskCommand + static_cast<UINT>(diskActions_.size());
            append(id, label, flags);
            diskActions_.push_back({operation, drive, image});
        };
        if (!disk.configured()) {
            action(DiskOperation::New, label(Message::NewDisk).c_str());
        } else {
            append(0, disk.path().filename().c_str(), MF_GRAYED);
            append(0, nullptr, MF_SEPARATOR);
            constexpr unsigned firstDisk = 2;
            for (unsigned number = 1; number <= disk.count(); ++number) {
                auto label = utf16(formatText(language_, Message::DiskImage, number));
                const auto name = disk.name(number);
                if (!name.empty()) {
                    std::wstring wide(name.size(), L'\0');
                    const auto length = MultiByteToWideChar(932, MB_ERR_INVALID_CHARS, name.data(),
                        static_cast<int>(name.size()), wide.data(), static_cast<int>(wide.size()));
                    if (length > 0) {
                        label += L"  ";
                        for (const auto c : std::wstring_view(wide).substr(0, length)) {
                            label += c;
                            if (c == L'&') {
                                label += c;
                            }
                        }
                    }
                }
                if (disk.writeProtected(number)) {
                    label += L"  ";
                    label += this->label(Message::WriteProtected);
                }
                action(DiskOperation::Select, label.c_str(), number,
                       disk.shares(other) && other.selected() == number ? MF_GRAYED : MF_STRING);
            }
            action(DiskOperation::Select, label(Message::NoDisk).c_str());
            const auto noDisk = firstDisk + static_cast<UINT>(disk.count());
            const auto checked = disk.selected() ? firstDisk + disk.selected() - 1 : noDisk;
            CheckMenuRadioItem(submenu, firstDisk, noDisk, checked, MF_BYPOSITION);
            append(0, nullptr, MF_SEPARATOR);
            action(DiskOperation::Release, label(Message::ReleaseDisk).c_str());
            action(DiskOperation::Save, disk.created() ? label(Message::Save).c_str() : label(Message::SaveAsMenu).c_str());
        }
        action(DiskOperation::Open, label(Message::SelectDisk).c_str());
    }
#else
    static_cast<void>(disks);
#endif
}

std::optional<Uint64> DiskMenu::takeResumeTime()
{
    return std::exchange(resumeTime_, std::nullopt);
}

} // namespace ace88::frontend
