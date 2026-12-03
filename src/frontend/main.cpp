#include "disk_dialog.h"
#include "disk_menu.h"
#include "host_clock.h"
#include "rom_files.h"
#include "sdl_frontend.h"

#ifdef _WIN32
#include "about_dialog.h"
#include "windows_resources.h"
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#endif

#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>

#include <charconv>
#include <format>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using namespace ace88;
using namespace ace88::frontend;
using Path = std::filesystem::path;

bool writeOutput(std::string_view text, bool diagnostic = false)
{
#ifdef _WIN32
    const DWORD stream = diagnostic ? STD_ERROR_HANDLE : STD_OUTPUT_HANDLE;
    auto handle = GetStdHandle(stream);
    if (!handle || handle == INVALID_HANDLE_VALUE) {
        AttachConsole(ATTACH_PARENT_PROCESS);
        handle = GetStdHandle(stream);
    }
    DWORD written = 0;
    return handle && handle != INVALID_HANDLE_VALUE &&
        WriteFile(handle, text.data(), static_cast<DWORD>(text.size()), &written, nullptr) &&
        written == text.size();
#else
    return bool((diagnostic ? std::cerr : std::cout) << text);
#endif
}

struct Options {
    RomSource roms{};
    std::array<Path, 2> disks;
    std::array<std::optional<unsigned>, 2> diskImages;
    Path rhythm;
    MachineConfig machine;
    std::optional<MachineModel> model;
    std::optional<bool> diskBoot;
    std::optional<Language> language;
    std::string renderer;
    bool noAudio = false;
};

constexpr auto usage =
    "Usage: ace88 [--rom-dir DIR | --pbios-dir DIR | --pc88-rom FILE] [options]\n"
    "  Default ROM location: roms next to ace88.exe\n"
    "  Use --pbios-dir DIR to select pbios explicitly.\n"
    "  --lang auto|ja|en (default: auto)\n"
    "  --font FILE  --kanji1 FILE  --rhythm-rom FILE\n"
    "  Default rhythm ROM: roms/rhythm.rom next to ace88.exe\n"
    "  --disk FILE  --disk2 FILE  --disk-boot | --rom-boot\n"
    "  --disk FILE mounts images 1 and 2 if present. --disk2 overrides drive 2.\n"
    "  --disk-image N  --disk2-image N (D88 image number, starting at 1)\n"
    "  --mode v1s|v1h|v2 (default: v2)\n"
    "  --model fa|ma (default: fa. MA adds expansion RAM, optional dictionary ROM, and 2HD with an 8 KiB disk ROM)\n"
    "  --clock 4|8  --wait  --monitor 15|24 (default: 24)\n"
    "  --text-rows 20|25 (BASIC startup, default: 25)\n"
    "  --renderer direct3d11|software (default: SDL auto-selection)\n"
    "  --sound opn|opna|opn+opna|opna+opna (default: opna)  --no-audio\n"
    "  Disk > Drive 1 / Drive 2 (Windows)\n"
    "  System > Reset / Mode / Clock / Sound (Windows)\n";

template<typename Char>
Options parseOptions(std::span<Char*> args)
{
    Options options;
    for (std::size_t i = 0; i < args.size(); ++i) {
        const Path arg(args[i]);
        const auto value = [&] {
            if (++i >= args.size() || Path(args[i]).native().starts_with(Path("--").native())) {
                throw std::runtime_error("Missing value for option " + arg.string());
            }
            return Path(args[i]);
        };

        if (arg == "--rom-dir" || arg == "--pbios-dir" || arg == "--pc88-rom") {
            if (!options.roms.path.empty()) {
                throw std::runtime_error("Specify one ROM input layout");
            }
            options.roms.path = value();
            options.roms.layout = arg == "--rom-dir" ? RomLayout::Fa :
                arg == "--pbios-dir" ? RomLayout::Pbios : RomLayout::P88sr;
        } else if (arg == "--lang") {
            const auto language = value();
            if (language == "ja") {
                options.language = Language::Japanese;
            } else if (language == "en") {
                options.language = Language::English;
            } else if (language == "auto") {
                options.language.reset();
            } else {
                throw std::runtime_error("--lang must be auto, ja or en");
            }
        } else if (arg == "--font") {
            options.roms.font = value();
        } else if (arg == "--kanji1") {
            options.roms.kanji1 = value();
        } else if (arg == "--rhythm-rom") {
            options.rhythm = value();
        } else if (arg == "--disk" || arg == "--disk2") {
            options.disks[arg == "--disk" ? 0 : 1] = value();
        } else if (arg == "--disk-image" || arg == "--disk2-image") {
            const auto number = value().string();
            unsigned index = 0;
            const auto [end, error] = std::from_chars(number.data(), number.data() + number.size(), index);
            if (error != std::errc{} || end != number.data() + number.size() || index == 0) {
                throw std::runtime_error("D88 image number must be a positive integer");
            }
            options.diskImages[arg == "--disk-image" ? 0 : 1] = index;
        } else if (arg == "--disk-boot" || arg == "--rom-boot") {
            const bool diskBoot = arg == "--disk-boot";
            if (options.diskBoot && *options.diskBoot != diskBoot) {
                throw std::runtime_error("Choose either --disk-boot or --rom-boot");
            }
            options.diskBoot = diskBoot;
        } else if (arg == "--mode") {
            const auto mode = value();
            if (mode == "v1s") {
                options.machine.mode = BasicMode::V1S;
            } else if (mode == "v1h") {
                options.machine.mode = BasicMode::V1H;
            } else if (mode == "v2") {
                options.machine.mode = BasicMode::V2;
            } else {
                throw std::runtime_error("Mode must be v1s, v1h or v2");
            }
        } else if (arg == "--model") {
            const auto model = value();
            if (model != "fa" && model != "ma") {
                throw std::runtime_error("Model must be fa or ma");
            }
            options.model = model == "ma" ? MachineModel::Ma : MachineModel::Fa;
        } else if (arg == "--clock") {
            const auto clock = value();
            if (clock != "4" && clock != "8") {
                throw std::runtime_error("Clock must be 4 or 8 MHz");
            }
            options.machine.clock = clock == "4" ? CpuClock::MHz4 : CpuClock::MHz8;
        } else if (arg == "--monitor") {
            const auto monitor = value();
            if (monitor != "15" && monitor != "24") {
                throw std::runtime_error("Monitor must be 15 or 24 kHz");
            }
            options.machine.monitor = monitor == "15" ? Monitor::kHz15 : Monitor::kHz24;
        } else if (arg == "--text-rows") {
            const auto rows = value();
            if (rows != "20" && rows != "25") {
                throw std::runtime_error("Text rows must be 20 or 25");
            }
            options.machine.textRows = rows == "20" ? TextRows::Rows20 : TextRows::Rows25;
        } else if (arg == "--renderer") {
            const auto renderer = value();
            if (renderer != "direct3d11" && renderer != "software") {
                throw std::runtime_error("--renderer must be direct3d11 or software");
            }
            options.renderer = renderer.string();
        } else if (arg == "--sound") {
            const auto sound = value();
            if (sound == "opn") {
                options.machine.sound = SoundConfig::Opn;
            } else if (sound == "opna") {
                options.machine.sound = SoundConfig::Opna;
            } else if (sound == "opn+opna") {
                options.machine.sound = SoundConfig::OpnOpna;
            } else if (sound == "opna+opna") {
                options.machine.sound = SoundConfig::OpnaOpna;
            } else {
                throw std::runtime_error("Unknown sound configuration");
            }
        } else if (arg == "--wait") {
            options.machine.memoryWait = true;
        } else if (arg == "--no-audio") {
            options.noAudio = true;
        } else {
            throw std::runtime_error("Unknown option " + arg.string());
        }
    }
    if (options.diskImages[0] && options.disks[0].empty()) {
        throw std::runtime_error("--disk-image requires --disk");
    }
    if (options.diskImages[1] && options.disks[0].empty() && options.disks[1].empty()) {
        throw std::runtime_error("--disk2-image requires --disk or --disk2");
    }
    return options;
}

Path romDirectory()
{
    const auto* base = SDL_GetBasePath();
    if (!base) {
        requireSdl(false, "Cannot find the application directory");
    }
    return std::filesystem::u8path(base) / "roms";
}

bool selectRom(RomSource& rom, const Path& root, std::optional<MachineModel> preferredModel, Language language)
{
    const auto sources = findRomSources(root, preferredModel);
    if (sources.empty()) {
        const auto rootName = root.u8string();
        throw UiError(Message::NoRom, std::string(rootName.begin(), rootName.end()));
    }

    int selected = 0;
    if (sources.size() > 1) {
        std::vector<std::string> labels;
        labels.reserve(sources.size());
        for (const auto& source : sources) {
            const auto name = (root.filename() / source.path.lexically_relative(root)).lexically_normal().u8string();
            const std::string utf8Name(name.begin(), name.end());
            labels.push_back(source.layout == RomLayout::P88sr ? utf8Name :
                formatText(language, source.layout == RomLayout::Ma ? Message::MaRom : Message::SplitRom, utf8Name));
        }
        std::vector<SDL_MessageBoxButtonData> buttons{
            {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, -1, text(language, Message::Cancel)}
        };
        for (int i = 0; i < static_cast<int>(labels.size()); ++i) {
            buttons.push_back({0, i, labels[i].c_str()});
        }
        selected = showChoice(nullptr, text(language, Message::SelectRom), text(language, Message::ChooseRom), buttons);
        if (selected < 0) {
            return false;
        }
    }
    rom.path = sources[selected].path;
    rom.layout = sources[selected].layout;
    return true;
}

struct SdlSession {
    SdlSession()
    {
#ifdef _WIN32
        const auto iconId = std::to_string(ACE88_ICON_RESOURCE_ID);
        SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON, iconId.c_str());
        SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON_SMALL, iconId.c_str());
#endif
        requireSdl(SDL_Init(SDL_INIT_VIDEO), "Cannot initialize SDL video");
    }

    ~SdlSession() { SDL_Quit(); }
};

void run(std::unique_ptr<Machine> running, std::array<DiskFile, 2>& disks,
         MachineConfig config, const RomImages& roms, RomLayout layout, bool chooseStartupDisk,
         bool noAudio, const char* rendererName, Language language)
{
    SdlSession session;
    Display display(rendererName);
    std::optional<Audio> audio;
    if (!noAudio) {
        try {
            requireSdl(SDL_InitSubSystem(SDL_INIT_AUDIO), "Cannot initialize SDL audio");
            audio.emplace();
        } catch (const std::runtime_error& error) {
            writeOutput(std::string(error.what()) + '\n', true);
        }
    }

    const auto window = display.windowId();
    auto* const sdlWindow = SDL_GetWindowFromID(window);
    const auto useAudio = [&](auto operation, const auto&... args) {
        if (audio) {
            try {
                ((*audio).*operation)(args...);
            } catch (const std::runtime_error& error) {
                audio.reset();
                if (!writeOutput(std::string(error.what()) + '\n', true)) {
                    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, text(language, Message::AudioDisabled),
                                             error.what(), sdlWindow);
                }
            }
        }
    };
    DiskMenu menu(sdlWindow, language);
    menu.showSettings(config);
    if (chooseStartupDisk) {
        display.draw(running->videoFrame());
        display.present();
        performDiskAction(sdlWindow, *running, disks, {DiskOperation::Open, 0}, language);
    }
    menu.showDisks(disks);
    bool focused = SDL_GetWindowFlags(sdlWindow) & SDL_WINDOW_INPUT_FOCUS;
    bool fitFullscreen = false;
    const auto updateCursor = [&] {
        constexpr auto playing = SDL_WINDOW_FULLSCREEN | SDL_WINDOW_INPUT_FOCUS | SDL_WINDOW_MOUSE_FOCUS;
        const bool visible = (SDL_GetWindowFlags(sdlWindow) & playing) != playing;
        if (SDL_CursorVisible() != visible) {
            requireSdl(visible ? SDL_ShowCursor() : SDL_HideCursor(), "Cannot change cursor visibility");
        }
    };
    Keyboard keyboard;
    HostClock clock(SDL_GetTicksNS());
    bool unthrottled = false;
    std::uint64_t speedSampleTime = 0;
    Machine::Tick speedSampleTick = 0;
    std::vector<StereoSample> pcm;
    std::vector<SDL_Event> input;
    std::uint64_t nextPresent = 0;
    std::uint64_t discardInputBefore = 0;
    bool displayPaused = false;
    const auto pauseDisplay = [&](const char* error) {
        displayPaused = true;
        keyboard.releaseAll(*running);
        useAudio(&Audio::reset);
        const auto message = std::string(error) + "\n\n" + text(language, Message::DisplaySaveInstructions);
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, text(language, Message::DisplayPaused), message.c_str(), sdlWindow);
    };
    constexpr std::uint64_t frameInterval = 1'000'000'000 / 60;
    constexpr std::uint64_t speedSampleInterval = 500'000'000;
    constexpr auto executionChunk = Machine::ticksPerSecond / 250; // Four virtual milliseconds.

    for (;;) {
        auto& machine = *running;
        input.clear();
        bool closing = false;
        bool popup = false;
        std::optional<SDL_EventType> renderEvent;
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            switch (event.type) {
            case SDL_EVENT_QUIT:
                closing = true;
                break;
            case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                if (event.window.windowID == window) {
                    closing = true;
                }
                break;
            case SDL_EVENT_WINDOW_FOCUS_LOST:
            case SDL_EVENT_WINDOW_FOCUS_GAINED:
                if (event.window.windowID == window) {
                    input.push_back(event);
                }
                break;
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_KEY_UP:
                if (event.key.windowID == window) {
                    input.push_back(event);
                }
                break;
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (event.button.windowID == window && event.button.button == SDL_BUTTON_RIGHT &&
                    (SDL_GetWindowFlags(sdlWindow) & SDL_WINDOW_FULLSCREEN)) {
                    popup = true;
                }
                break;
            case SDL_EVENT_RENDER_DEVICE_RESET:
            case SDL_EVENT_RENDER_DEVICE_LOST:
                if (event.render.windowID == window) {
                    renderEvent = static_cast<SDL_EventType>(event.type);
                }
                break;
            }
        }

        if (renderEvent == SDL_EVENT_RENDER_DEVICE_RESET) {
            display.invalidateFrameTexture();
            nextPresent = 0;
            if (displayPaused) {
                displayPaused = false;
                discardInputBefore = SDL_GetTicksNS();
                clock.resume(discardInputBefore);
                speedSampleTime = discardInputBefore;
                speedSampleTick = machine.now();
            }
        } else if (renderEvent == SDL_EVENT_RENDER_DEVICE_LOST && !displayPaused) {
            pauseDisplay(text(language, Message::RenderDeviceLost));
        }

        auto action = menu.takeAction();
        auto diskAction = menu.takeDiskAction();
        if (const auto resumedAt = menu.takeResumeTime()) {
            clock.resume(*resumedAt);
            speedSampleTime = *resumedAt;
            speedSampleTick = machine.now();
            discardInputBefore = *resumedAt;
            keyboard.releaseAll(machine);
            focused = SDL_GetWindowFlags(sdlWindow) & SDL_WINDOW_INPUT_FOCUS;
            useAudio(&Audio::reset);
        }
        const auto now = SDL_GetTicksNS();
        if (!displayPaused && !unthrottled && clock.advance(now)) {
            useAudio(&Audio::reset);
        }
        pcm.clear();
        auto* samples = audio ? &pcm : nullptr;
        bool toggleSpeed = false;
        for (const auto& pending : input) {
            if (pending.common.timestamp < discardInputBefore) {
                continue;
            }
            if (!displayPaused && !unthrottled) {
                machine.runUntil(std::max(machine.now(), clock.tickAt(pending.common.timestamp)), samples);
            }
            if (pending.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
                focused = false;
                keyboard.releaseAll(machine);
            } else if (pending.type == SDL_EVENT_WINDOW_FOCUS_GAINED) {
                focused = true;
            } else if (focused) {
                if (pending.key.scancode == SDL_SCANCODE_F12) {
                    if (pending.key.down && !pending.key.repeat) {
                        toggleSpeed = !toggleSpeed;
                    }
                } else if (pending.key.scancode == SDL_SCANCODE_END) {
                    if (pending.key.down && !pending.key.repeat && !action) {
                        action = MenuAction::Reset;
                    }
                } else if (!displayPaused) {
                    keyboard.key(machine, pending.key);
                }
            }
        }
        if (!displayPaused && !unthrottled) {
            machine.runUntil(clock.endTick(), samples);
            clock.finish();
        } else if (!displayPaused && !toggleSpeed && !closing && !action && !diskAction && !popup) {
            machine.runUntil(machine.now() + executionChunk, samples);
        }
        if (toggleSpeed) {
            unthrottled = !unthrottled;
            useAudio(&Audio::reset);
            speedSampleTime = SDL_GetTicksNS();
            speedSampleTick = machine.now();
            clock = HostClock(speedSampleTime, speedSampleTick);
            requireSdl(SDL_SetWindowTitle(sdlWindow, unthrottled ? text(language, Message::FullSpeed) : "ace88"),
                       "Cannot set window title");
        }
        if (closing || action || diskAction || popup) {
            keyboard.releaseAll(machine);
            useAudio(&Audio::reset);
            requireSdl(SDL_ShowCursor(), "Cannot show cursor for menus");
            if (popup && !closing) {
                try {
                    menu.showFullscreenMenu(fitFullscreen);
                } catch (const std::runtime_error& error) {
                    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, text(language, Message::FullscreenMenuError),
                                             error.what(), sdlWindow);
                }
                action = menu.takeAction();
                diskAction = menu.takeDiskAction();
            }
            if (closing) {
                if (confirmDiskChanges(sdlWindow, machine, 0, disks, language) &&
                    (disks[0].shares(disks[1]) || confirmDiskChanges(sdlWindow, machine, 1, disks, language))) {
                    return;
                }
            } else if (diskAction) {
                performDiskAction(sdlWindow, machine, disks, *diskAction, language);
                menu.showDisks(disks);
#ifdef _WIN32
            } else if (action == MenuAction::About) {
                showAbout(sdlWindow, language);
#endif
            } else if (action == MenuAction::Fullscreen || action == MenuAction::ExitFullscreen ||
                       action == MenuAction::IntegerScale || action == MenuAction::FitToScreen) {
                try {
                    if (action == MenuAction::Fullscreen || action == MenuAction::ExitFullscreen) {
                        menu.setFullscreen(action == MenuAction::Fullscreen);
                    } else {
                        fitFullscreen = action == MenuAction::FitToScreen;
                    }
                    display.setFullscreenFit(fitFullscreen);
                    nextPresent = 0;
                } catch (const std::runtime_error& error) {
                    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, text(language, Message::DisplayModeError),
                                             error.what(), sdlWindow);
                }
            } else if (action) {
                auto requested = config;
                switch (*action) {
                case MenuAction::V1S: requested.mode = BasicMode::V1S; break;
                case MenuAction::V1H: requested.mode = BasicMode::V1H; break;
                case MenuAction::V2: requested.mode = BasicMode::V2; break;
                case MenuAction::MHz4: requested.clock = CpuClock::MHz4; break;
                case MenuAction::MHz8: requested.clock = CpuClock::MHz8; break;
                case MenuAction::Opn: requested.sound = SoundConfig::Opn; break;
                case MenuAction::Opna: requested.sound = SoundConfig::Opna; break;
                case MenuAction::OpnOpna: requested.sound = SoundConfig::OpnOpna; break;
                case MenuAction::OpnaOpna: requested.sound = SoundConfig::OpnaOpna; break;
                default: break;
                }
                if (*action == MenuAction::Reset || requested.mode != config.mode ||
                    requested.clock != config.clock || requested.sound != config.sound) {
                    try {
                        running = restartMachine(machine, requested, roms, layout);
                        config = requested;
                        menu.showSettings(config);
                        keyboard = Keyboard{};
                        clock = HostClock(SDL_GetTicksNS());
                        nextPresent = 0;
                    } catch (const std::runtime_error& error) {
                        const auto message = errorText(language, error);
                        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, text(language, Message::ResetError),
                                                 message.c_str(), sdlWindow);
                    }
                }
            }
            discardInputBefore = SDL_GetTicksNS();
            clock.resume(discardInputBefore);
            speedSampleTime = discardInputBefore;
            speedSampleTick = running->now();
            focused = SDL_GetWindowFlags(sdlWindow) & SDL_WINDOW_INPUT_FOCUS;
            updateCursor();
            continue;
        }
        updateCursor();
        if (!displayPaused && !toggleSpeed) {
            useAudio(&Audio::queue, pcm, unthrottled);
        }
        if (!displayPaused && unthrottled && !toggleSpeed && now - speedSampleTime >= speedSampleInterval) {
            const auto measuredAt = SDL_GetTicksNS();
            const auto ratio = static_cast<double>(machine.now() - speedSampleTick) * 1'000'000'000 /
                               (static_cast<double>(measuredAt - speedSampleTime) * Machine::ticksPerSecond);
            const int decimals = ratio < 1 ? 3 : ratio < 10 ? 2 : 1;
            const auto title = formatText(language, Message::FullSpeedRatio, ratio, decimals);
            requireSdl(SDL_SetWindowTitle(sdlWindow, title.c_str()), "Cannot set window title");
            speedSampleTime = measuredAt;
            speedSampleTick = machine.now();
        }

        if (!displayPaused && now >= nextPresent) {
            const auto& frame = machine.videoFrame();
            try {
                display.draw(frame);
                display.present();
            } catch (const std::runtime_error& error) {
                pauseDisplay(error.what());
            }
            nextPresent = now + frameInterval;
        }
        if (!unthrottled || displayPaused) {
            SDL_Delay(1);
        }
    }
}

int appMain(int argc, Path::value_type** argv)
{
    auto language = Language::English;
    try {
        if (argc == 2 && Path(argv[1]) == "--help") {
            writeOutput(usage);
            return 0;
        }
        SDL_SetMainReady();
        auto options = parseOptions(std::span(argv + 1, static_cast<std::size_t>(argc - 1)));
        language = selectLanguage(options.language);
        const auto directory = romDirectory();
        if (options.roms.path.empty() && !selectRom(options.roms, directory, options.model, language)) {
            return 0;
        }
        std::string romDiagnostics;
        auto roms = loadRoms(options.roms, &romDiagnostics);
        if (!romDiagnostics.empty() && !writeOutput(romDiagnostics, true)) {
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, text(language, Message::OptionalRomIgnored),
                                     romDiagnostics.c_str(), nullptr);
        }
        if (options.model) {
            options.machine.model = *options.model;
        }
        options.machine.diskBoot = options.diskBoot.value_or(options.roms.layout == RomLayout::Pbios);
        roms.rhythm = loadOptionalRhythmRom(directory, options.rhythm);
        auto machine = std::make_unique<Machine>(options.machine, roms);
        std::array<DiskFile, 2> disks;
        DiskFile::mountSet(*machine, disks, DiskFile::loadSet(options.disks, options.diskImages));
        run(std::move(machine), disks, options.machine, roms, options.roms.layout,
            options.diskBoot.value_or(false) && !disks[0].selected(), options.noAudio,
            options.renderer.empty() ? nullptr : options.renderer.c_str(), language);
        return 0;
    } catch (const std::exception& error) {
        if (!writeOutput(std::string(error.what()) + '\n', true)) {
            const auto message = errorText(language, error);
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, text(language, Message::StartupError), message.c_str(), nullptr);
        }
        return 1;
    }
}

} // namespace

#ifdef _WIN32
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    int argc = 0;
    const std::unique_ptr<wchar_t*, decltype(&LocalFree)> argv(
        CommandLineToArgvW(GetCommandLineW(), &argc), LocalFree);
    if (!argv) {
        SDL_SetMainReady();
        const auto language = selectLanguage();
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, text(language, Message::StartupError),
                                 text(language, Message::CommandLineError), nullptr);
        return 1;
    }
    return appMain(argc, argv.get());
}
#else
int main(int argc, char** argv)
{
    return appMain(argc, argv);
}
#endif
