#include "disk_menu.h"
#include "sdl_frontend.h"

#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string_view>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <ime.h>
#endif

namespace {

using namespace ace88;
using namespace ace88::frontend;

void expect(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void verifyFrame(unsigned height, SDL_Renderer* renderer, Display& display)
{
    VideoFrame frame{640, height, std::vector<std::uint32_t>(640 * height, 0x000000FF)};
    std::ranges::fill(frame.pixels.begin(), frame.pixels.begin() + frame.pixels.size() / 2,
                      0x00FF0000);
    display.draw(frame);
    std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> image(
        SDL_RenderReadPixels(renderer, nullptr), SDL_DestroySurface);
    requireSdl(bool(image), "Cannot read back frame");
    Uint8 r, g, b, a;
    requireSdl(SDL_ReadSurfacePixel(image.get(), image->w / 2, image->h / 3, &r, &g, &b, &a),
               "Cannot read upper pixel");
    expect(r == 255 && g == 0 && b == 0, "Upper frame color/order");
    requireSdl(SDL_ReadSurfacePixel(image.get(), image->w / 2, image->h * 2 / 3, &r, &g, &b, &a),
               "Cannot read lower pixel");
    expect(r == 0 && g == 0 && b == 255, "Lower frame color/order");
    display.present();
}

void keyboard()
{
    RomImages roms;
    const std::uint8_t code[]{
        0xDB, 8, 0x32, 0, 0x90, 0xDB, 0x0E, 0x32, 1, 0x90,
        0xDB, 9, 0x32, 2, 0x90, 0xDB, 0x0C, 0x32, 3, 0x90,
        0xDB, 0x0A, 0x32, 4, 0x90, 0xC3, 0, 0};
    std::ranges::copy(code, roms.n88.emplace().begin());
    Machine machine({}, roms);
    Keyboard keyboard;
    const auto send = [&](SDL_Scancode scan, bool down, bool repeat = false) {
        SDL_KeyboardEvent event{};
        event.scancode = scan;
        event.down = down;
        event.repeat = repeat;
        keyboard.key(machine, event);
    };
    const auto run = [&] { machine.runUntil(machine.now() + 500); };
    send(SDL_SCANCODE_LCTRL, true);
    send(SDL_SCANCODE_RCTRL, true);
    send(SDL_SCANCODE_RCTRL, true, true);
    send(SDL_SCANCODE_LCTRL, false);
    send(SDL_SCANCODE_KP_ENTER, true);
    send(SDL_SCANCODE_F6, true);
    run();
    expect(machine.peek(0x9000) == 0x3f && machine.peek(0x9001) == 0xfd &&
           machine.peek(0x9002) == 0xfd && machine.peek(0x9003) == 0xfe,
           "Ctrl aliases, keypad Return, F6 and F1/SHIFT compatibility");
    send(SDL_SCANCODE_RCTRL, false);
    run();
    expect(machine.peek(0x9000) == 0xbf, "Releasing the last Ctrl preserves F6's Shift bit");
    keyboard.releaseAll(machine);
    send(SDL_SCANCODE_LCTRL, true);
    send(SDL_SCANCODE_LALT, true);
    send(SDL_SCANCODE_F1, true);
    send(SDL_SCANCODE_F2, true);
    send(SDL_SCANCODE_F10, true);
    run();
    // F10 appears as F5 plus SHIFT on the legacy matrix as well as on row 0Ch.
    expect(machine.peek(0x9000) == 0x2f && machine.peek(0x9002) == 0xd9 &&
           machine.peek(0x9003) == 0xef, "Ctrl, Alt and F1/F2/F10 reach the guest together");
    send(SDL_SCANCODE_RALT, true);
    send(SDL_SCANCODE_LALT, false);
    run();
    expect(machine.peek(0x9000) == 0x2f, "Right Alt also holds GRAPH");
    keyboard.releaseAll(machine);
    run();
    for (std::uint16_t address = 0x9000; address <= 0x9003; ++address) {
        expect(machine.peek(address) == 0xff, "Focus loss releases the keyboard");
    }
    expect(machine.peek(0x9004) == 0xff, "CAPS starts unlocked");
    send(SDL_SCANCODE_CAPSLOCK, true);
    send(SDL_SCANCODE_CAPSLOCK, true); // Duplicate key-down.
    send(SDL_SCANCODE_CAPSLOCK, true, true);
    send(SDL_SCANCODE_CAPSLOCK, false);
    run();
    expect(machine.peek(0x9004) == 0x7f, "First CAPS press locks across key-up and repeat");

    send(SDL_SCANCODE_TAB, true);
    run();
    expect(machine.peek(0x9004) == 0x7e, "TAB shares the CAPS matrix row");
    keyboard.releaseAll(machine);
    run();
    expect(machine.peek(0x9004) == 0x7f, "Focus loss releases TAB and preserves CAPS lock");

    send(SDL_SCANCODE_CAPSLOCK, true);
    send(SDL_SCANCODE_CAPSLOCK, false);
    run();
    expect(machine.peek(0x9004) == 0xff, "Second CAPS press unlocks");
}

#ifdef _WIN32
void japaneseMenu()
{
    Display display;
    auto* window = SDL_GetWindowFromID(display.windowId());
    const auto hwnd = static_cast<HWND>(SDL_GetPointerProperty(
        SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    if (!hwnd) {
        return;
    }
    DiskMenu menu(window, Language::Japanese);
    menu.showDisks({});
    const auto bar = GetMenu(hwnd);
    const auto system = GetSubMenu(bar, 1);
    const auto drive = GetSubMenu(GetSubMenu(bar, 0), 0);
    wchar_t caption[64]{};
    expect(GetMenuStringW(bar, 0, caption, 64, MF_BYPOSITION) && std::wstring_view(caption) == L"ディスク" &&
               GetMenuStringW(system, 0, caption, 64, MF_BYPOSITION) && std::wstring_view(caption) == L"リセット" &&
               GetMenuStringW(drive, 1, caption, 64, MF_BYPOSITION) &&
               std::wstring_view(caption) == L"ディスクイメージを選択...",
           "Japanese captions reach native menus in UTF-16");
    SendMessageW(hwnd, WM_MENUCOMMAND, 0, reinterpret_cast<LPARAM>(system));
    expect(menu.takeAction() == MenuAction::Reset, "Japanese Reset keeps the same command");
    SendMessageW(hwnd, WM_MENUCOMMAND, 1, reinterpret_cast<LPARAM>(drive));
    const auto open = menu.takeDiskAction();
    expect(open && open->operation == DiskOperation::Open && open->drive == 0,
           "Japanese disk selection keeps the same command and drive");
}

void nativeMenu(DiskMenu& menu, Display& display, SDL_Window* window, int width, int height)
{
    const auto hwnd = static_cast<HWND>(SDL_GetPointerProperty(
        SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr));
    if (!hwnd) {
        return;
    }
    RECT client{};
    expect(GetClientRect(hwnd, &client) && client.right == width && client.bottom == height,
           "The native menu preserves the original SDL client area");
    const auto bar = GetMenu(hwnd);
    MENUINFO style{};
    style.cbSize = sizeof(style);
    style.fMask = MIM_STYLE;
    expect(GetMenuInfo(bar, &style) && (style.dwStyle & MNS_NOTIFYBYPOS),
           "Position-based notifications must be enabled on the menu bar itself");
    const auto disk = GetSubMenu(bar, 0);
    expect(disk && GetMenuItemCount(disk) == 2, "Windows Disk menu has only the drive submenus");
    const auto system = GetSubMenu(bar, 1);
    expect(system && GetMenuItemCount(system) == 4, "Windows System menu has Reset, Mode, Clock and Sound");
    wchar_t caption[32]{};
    const auto view = GetSubMenu(bar, 2);
    expect(view && GetMenuItemCount(view) == 1 &&
               GetMenuStringW(bar, 2, caption, 32, MF_BYPOSITION) &&
               std::wstring_view(caption) == L"View" &&
               GetMenuStringW(view, 0, caption, 32, MF_BYPOSITION) &&
               std::wstring_view(caption) == L"Fullscreen",
           "Windows View menu offers Fullscreen");
    SendMessageW(hwnd, WM_MENUCOMMAND, 0, reinterpret_cast<LPARAM>(view));
    expect(menu.takeAction() == MenuAction::Fullscreen && !menu.takeAction(),
           "Fullscreen menu requests the transition once");
    const auto help = GetSubMenu(bar, 3);
    expect(help && GetMenuItemCount(help) == 1 &&
               GetMenuStringW(bar, 3, caption, 32, MF_BYPOSITION) &&
               std::wstring_view(caption) == L"Help" &&
               GetMenuStringW(help, 0, caption, 32, MF_BYPOSITION) &&
               std::wstring_view(caption) == L"About ace88",
           "Windows Help menu offers About ace88");
    SendMessageW(hwnd, WM_MENUCOMMAND, 0, reinterpret_cast<LPARAM>(help));
    expect(menu.takeAction() == MenuAction::About && !menu.takeAction() && !menu.takeDiskAction(),
           "About is delivered once as a non-disk action");
    for (unsigned drive = 0; drive < 2; ++drive) {
        const auto submenu = GetSubMenu(disk, drive);
        expect(submenu && GetMenuItemCount(submenu) == 2, "An unassigned drive offers New and Select");
        SendMessageW(hwnd, WM_MENUCOMMAND, 0, reinterpret_cast<LPARAM>(submenu));
        const auto create = menu.takeDiskAction();
        expect(create && create->operation == DiskOperation::New && create->drive == drive,
               "New Blank Disk is routed to the chosen drive");
        SendMessageW(hwnd, WM_MENUCOMMAND, 1, reinterpret_cast<LPARAM>(submenu));
        const auto open = menu.takeDiskAction();
        expect(open && open->operation == DiskOperation::Open && open->drive == drive &&
               !menu.takeDiskAction(), "Select Disk Image is routed to the chosen drive once");
    }
    const auto path = std::filesystem::path("m7-menu-layout-" + std::to_string(SDL_GetTicksNS()) + ".d88");
    DiskFile::create(path);
    auto candidates = DiskFile::loadSet({path, {}});
    std::filesystem::remove(path);
    auto machine = std::make_unique<Machine>();
    std::array<DiskFile, 2> disks;
    DiskFile::mountSet(*machine, disks, std::move(candidates));
    menu.showDisks(disks);
    const auto drive1 = GetSubMenu(disk, 0);
    const auto state = [&](unsigned position) { return GetMenuState(drive1, position, MF_BYPOSITION); };
    expect(GetMenuItemCount(drive1) == 8 && (state(1) & MF_SEPARATOR) && (state(4) & MF_SEPARATOR),
           "Separators follow the filename and No Disk Selected");
    expect((state(2) & MF_CHECKED) && !(state(3) & MF_CHECKED), "Disk 1 is checked after the first separator");
    SendMessageW(hwnd, WM_MENUCOMMAND, 1, reinterpret_cast<LPARAM>(drive1));
    expect(!menu.takeDiskAction(), "Separators do not select a disk");
    SendMessageW(hwnd, WM_MENUCOMMAND, 3, reinterpret_cast<LPARAM>(drive1));
    const auto unselect = menu.takeDiskAction();
    expect(unselect && unselect->operation == DiskOperation::Select && unselect->image == 0,
           "No Disk Selected still routes to the empty drive action");
    disks[0].deselect(*machine, 0);
    menu.showDisks(disks);
    expect(!(state(2) & MF_CHECKED) && (state(3) & MF_CHECKED), "No Disk Selected becomes checked");

    SendMessageW(hwnd, WM_MENUCOMMAND, 0, reinterpret_cast<LPARAM>(system));
    expect(menu.takeAction() == MenuAction::Reset && !menu.takeAction(), "Reset command is delivered once");
    const auto mode = GetSubMenu(system, 1), clock = GetSubMenu(system, 2);
    const auto sound = GetSubMenu(system, 3);
    expect(mode && GetMenuItemCount(mode) == 3 && clock && GetMenuItemCount(clock) == 2,
           "All BASIC mode and clock options are available");
    expect(sound && GetMenuItemCount(sound) == 4, "All sound configurations are available");
    const auto checkOptions = [&](HMENU group, std::span<const MenuAction> actions, unsigned selected) {
        for (unsigned i = 0; i < actions.size(); ++i) {
            expect(((GetMenuState(group, i, MF_BYPOSITION) & MF_CHECKED) != 0) == (i == selected),
                   "Only the current setting is checked");
            SendMessageW(hwnd, WM_MENUCOMMAND, i, reinterpret_cast<LPARAM>(group));
            expect(menu.takeAction() == actions[i] && !menu.takeAction(), "Setting command is delivered once");
        }
    };
    constexpr MenuAction modes[]{MenuAction::V1S, MenuAction::V1H, MenuAction::V2};
    constexpr MenuAction clocks[]{MenuAction::MHz4, MenuAction::MHz8};
    constexpr MenuAction sounds[]{MenuAction::Opn, MenuAction::Opna, MenuAction::OpnOpna, MenuAction::OpnaOpna};
    menu.showSettings({});
    checkOptions(mode, modes, 2);
    checkOptions(clock, clocks, 0);
    checkOptions(sound, sounds, 1);
    menu.showSettings({.clock = CpuClock::MHz8, .sound = SoundConfig::OpnaOpna, .mode = BasicMode::V1S});
    checkOptions(mode, modes, 0);
    checkOptions(clock, clocks, 1);
    checkOptions(sound, sounds, 3);
    SendMessageW(hwnd, WM_SYSCOMMAND, SC_KEYMENU, 0);
    expect(!menu.takeAction() && !menu.takeDiskAction() && !menu.takeResumeTime(),
           "Native keyboard menu activation is suppressed");

    struct KeyMessage {
        UINT message;
        WPARAM key;
        LPARAM state;
        SDL_Scancode scancode;
    };
    constexpr KeyMessage keys[]{
        {WM_KEYDOWN, VK_CONTROL, 0x001d0001, SDL_SCANCODE_LCTRL},
        {WM_SYSKEYDOWN, VK_MENU, 0x20380001, SDL_SCANCODE_LALT},
        {WM_KEYDOWN, VK_F1, 0x003b0001, SDL_SCANCODE_F1},
        {WM_KEYDOWN, VK_F2, 0x003c0001, SDL_SCANCODE_F2},
        {WM_SYSKEYDOWN, VK_F10, 0x00440001, SDL_SCANCODE_F10},
        {WM_KEYDOWN, VK_CAPITAL, 0x003a0001, SDL_SCANCODE_CAPSLOCK}
    };
    for (const auto& key : keys) {
        SendMessageW(hwnd, key.message, key.key, key.state);
        SendMessageW(hwnd, key.message + 1, key.key, key.state | 0xc0000000);
        bool down = false, up = false;
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) {
                if (event.key.scancode == key.scancode) {
                    down |= event.key.down;
                    up |= !event.key.down;
                }
            }
        }
        expect(down && up && !menu.takeAction() && !menu.takeDiskAction() && !menu.takeResumeTime(),
               "Windows key down and up reach SDL without activating the disk menu");
    }
    for (const auto message : {WM_KEYDOWN, WM_KEYDOWN, WM_SYSKEYDOWN}) {
        // The Windows alphanumeric notification has bit 30 set and no matching key-up.
        SendMessageW(hwnd, message, VK_DBE_ALPHANUMERIC, 0x403a0001);
        std::vector<bool> capsEdges;
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if ((event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) &&
                event.key.scancode == SDL_SCANCODE_CAPSLOCK) {
                expect(!event.key.repeat, "The alphanumeric key produces a fresh CAPS press");
                capsEdges.push_back(event.key.down);
            }
        }
        expect(capsEdges == std::vector<bool>{true, false},
               "Each alphanumeric notification produces one CAPS press and release");
    }
    SendMessageW(hwnd, WM_EXITMENULOOP, FALSE, 0);
    expect(menu.takeResumeTime().has_value() && !menu.takeResumeTime(),
           "Returning from mouse menu tracking supplies one resume timestamp");

    menu.setFullscreen(true);
    display.setFullscreenFit(false);
    expect((SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) && !GetMenu(hwnd) &&
               !SDL_GetWindowFullscreenMode(window), "Fullscreen uses the desktop mode and hides the menu bar");
    auto* renderer = SDL_GetRenderer(window);
    SDL_FRect region{};
    int outputWidth = 0, outputHeight = 0;
    requireSdl(SDL_GetRenderOutputSize(renderer, &outputWidth, &outputHeight), "Cannot get fullscreen output size");
    requireSdl(SDL_GetRenderLogicalPresentationRect(renderer, &region), "Cannot get integer scaling rectangle");
    const int factor = std::min(outputWidth / 640, outputHeight / 400);
    expect(factor >= 1 && region.w == 640 * factor && region.h == 400 * factor,
           "Fullscreen starts at the largest fitting integer multiple");
    verifyFrame(400, renderer, display);

    display.setFullscreenFit(true);
    requireSdl(SDL_GetRenderLogicalPresentationRect(renderer, &region), "Cannot get fit scaling rectangle");
    expect((region.w == outputWidth || region.h == outputHeight) &&
               std::abs(region.w * 400 - region.h * 640) <= 640,
           "Fit uses the available area and preserves the 8:5 aspect ratio");
    verifyFrame(200, renderer, display);
    menu.showDisks(disks);
    SendMessageW(hwnd, WM_MENUCOMMAND, 7, reinterpret_cast<LPARAM>(drive1));
    const auto fullscreenOpen = menu.takeDiskAction();
    expect(fullscreenOpen && fullscreenOpen->operation == DiskOperation::Open && fullscreenOpen->drive == 0,
           "Drive commands still route while the native menu bar is detached");

    menu.setFullscreen(false);
    display.setFullscreenFit(true);
    int restoredWidth = 0, restoredHeight = 0;
    requireSdl(SDL_GetWindowSizeInPixels(window, &restoredWidth, &restoredHeight), "Cannot get restored window size");
    expect(!(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) && GetMenu(hwnd) == bar &&
               restoredWidth == width && restoredHeight == height,
           "Leaving fullscreen restores the menu bar and the windowed client size");
}
#endif

void smoke()
{
    Display display;
    auto* window = SDL_GetWindowFromID(display.windowId());
#ifdef _WIN32
    int width = 0, height = 0;
    requireSdl(SDL_GetWindowSizeInPixels(window, &width, &height), "Cannot read initial window size");
#endif
    DiskMenu menu(window);
    menu.showDisks({});
#ifdef _WIN32
    nativeMenu(menu, display, window, width, height);
#endif
    auto* renderer = SDL_GetRenderer(window);
    requireSdl(renderer != nullptr, "Cannot find renderer");
    verifyFrame(400, renderer, display);
    display.invalidateFrameTexture();
    verifyFrame(400, renderer, display);
    requireSdl(SDL_SetWindowSize(window, 800, 600), "Cannot resize test window");
    SDL_PumpEvents();
    verifyFrame(200, renderer, display);
    SDL_FRect rectangle{};
    requireSdl(SDL_GetRenderLogicalPresentationRect(renderer, &rectangle),
               "Cannot query presentation rectangle");
    expect(rectangle.y > 0, "A 4:3 window letterboxes the 8:5 display");

    RomImages roms;
    // Gate SSG channel A and set its volume before collecting the host PCM.
    const std::uint8_t code[]{
        0x3E,0x00,0xD3,0x44,0x3E,0x40,0xD3,0x45,
        0x3E,0x07,0xD3,0x44,0x3E,0x3E,0xD3,0x45,
        0x3E,0x08,0xD3,0x44,0x3E,0x06,0xD3,0x45,0x76};
    std::ranges::copy(code, roms.n88.emplace().begin());
    Machine machine({}, roms);
    std::vector<StereoSample> pcm;
    machine.runUntil(Machine::ticksPerSecond / 15, &pcm);
    expect(std::ranges::any_of(pcm, [](auto sample) { return sample.left != 0; }),
           "The real core produces SSG PCM for the playback stream");
    Audio audio;
    audio.queue(pcm);
    audio.queue(pcm);
    audio.reset();
    audio.queue(pcm, true);
    audio.queue(pcm, true);
    audio.reset();
    audio.queue(pcm);
    SDL_Delay(20);
    std::cout << SDL_GetCurrentVideoDriver() << '/' << SDL_GetRendererName(renderer)
              << ", audio " << SDL_GetCurrentAudioDriver() << '\n';
    keyboard();
}

} // namespace

int main()
{
    SDL_SetMainReady();
    try {
        requireSdl(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO), "Cannot initialize SDL");
        requireSdl(SDL_SetHintWithPriority(SDL_HINT_PREFERRED_LOCALES, "fr_FR,ja_JP,en_US", SDL_HINT_OVERRIDE),
                   "Cannot set locale test preference");
        expect(selectLanguage() == Language::Japanese && selectLanguage(Language::English) == Language::English,
               "Auto chooses the first supported language and explicit English overrides it");
        requireSdl(SDL_SetHintWithPriority(SDL_HINT_PREFERRED_LOCALES, "fr_FR,de_DE", SDL_HINT_OVERRIDE),
                   "Cannot set unsupported locale test preference");
        expect(selectLanguage() == Language::English && selectLanguage(Language::Japanese) == Language::Japanese,
               "Unsupported locales fall back to English and explicit Japanese overrides them");
        SDL_ResetHint(SDL_HINT_PREFERRED_LOCALES);
        expect(formatText(Language::Japanese, Message::Drive, 2) == "ドライブ 2" &&
               formatText(Language::English, Message::FullSpeedRatio, 5.25, 2) == "ace88 - Full speed 5.25x" &&
               formatText(Language::Japanese, Message::FullSpeedRatio, 5.25, 2) == "ace88 - 全力駆動 5.25 倍",
               "Both catalogs substitute drive numbers and speed with the requested precision");
        const UiError invalidImage(Message::InvalidD88, "disk.d88");
        expect(std::string_view(invalidImage.what()) == "Invalid D88 container: disk.d88" &&
               errorText(Language::Japanese, invalidImage) == "D88 ファイルの形式が不正です。\ndisk.d88",
               "GUI errors translate without changing English diagnostics or paths");
        smoke();
#ifdef _WIN32
        japaneseMenu();
#endif
        SDL_Quit();
        return 0;
    } catch (const std::exception& error) {
        SDL_Quit();
        std::cerr << error.what() << '\n';
        return 1;
    }
}
