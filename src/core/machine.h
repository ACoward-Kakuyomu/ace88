#pragma once

#include "disk_subsystem.h"
#include "graphics_display.h"
#include "sound.h"
#include "text_display.h"

#include <z80.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace ace88 {

enum class CpuClock { MHz4, MHz8 };
enum class BasicMode { V1S, V1H, V2 };
enum class MachineModel { Fa, Ma };
enum class TextRows { Rows20, Rows25 };

struct MachineConfig {
    CpuClock clock = CpuClock::MHz4;
    bool memoryWait = false;
    Monitor monitor = Monitor::kHz24;
    SoundConfig sound = SoundConfig::Opna;
    bool diskBoot = false;
    BasicMode mode = BasicMode::V2;
    MachineModel model = MachineModel::Fa;
    TextRows textRows = TextRows::Rows25;
};

struct RomImages {
    using Basic = std::array<std::uint8_t, 0x8000>;
    using Expansion = std::array<std::uint8_t, 0x2000>;
    using Kanji = std::array<std::uint8_t, 0x20000>;
    using Dictionary = std::array<std::uint8_t, 0x80000>;
    std::optional<Basic> n88;
    std::optional<Basic> n;
    std::array<std::optional<Expansion>, 4> expansion;
    std::optional<CharacterRom> font;
    std::optional<DiskSubsystem::Rom> disk;
    std::optional<RhythmRom> rhythm;
    std::shared_ptr<const Kanji> kanji1;
    std::shared_ptr<const Kanji> kanji2;
    std::shared_ptr<const Dictionary> dictionary;
};

class Machine {
public:
    using Tick = std::uint64_t;
    static constexpr Tick ticksPerSecond = opnaClockHz;
    static constexpr auto audioSampleRate = ticksPerSecond / Sound::ticksPerSample;

    explicit Machine(MachineConfig config = {}, const RomImages& roms = {});
    bool supports2Hd() const { return supports2Hd_; }

    // Run through the given virtual time, including any CPU work due at that tick.
    // Appends PCM generated in this interval when a destination is supplied.
    void runUntil(Tick deadline, std::vector<StereoSample>* audio = nullptr);
    void setMuted(bool muted) { muted_ = muted; }
    Tick now() const { return now_; }
    Tick cpuTStates() const { return now_ / ticksPerTState_; }
    bool halted() const { return (pins_ & Z80_HALT) != 0; }
    std::uint8_t peek(std::uint16_t address) const;
    const TextFrame& textFrame() const { return display_.frame(); }
    // Composes the latest completed frame. The returned RGB buffer is reused on subsequent requests.
    const VideoFrame& videoFrame() const { return graphics_.frame(); }
    // Mounts a copy. Failure (including a transfer in progress on this drive) leaves it unchanged.
    bool mountD88(unsigned drive, std::span<const std::uint8_t> image, unsigned imageNumber = 1);
    // Empty spans leave their drives unchanged. A failed mount leaves both drives unchanged.
    bool mountD88(const std::array<std::span<const std::uint8_t>, 2>& images);
    // An in-flight transfer on this drive prevents ejection.
    bool ejectD88(unsigned drive);
    // Borrowed image bytes, valid until media on this drive change or the machine is destroyed.
    std::span<const std::uint8_t> diskImage(unsigned drive) const;
    // The host supplies each change in virtual time order.
    bool setKey(Tick time, unsigned row, unsigned bit, bool pressed);
    void preserveExtendedRamFrom(const Machine& previous);

private:
    static constexpr std::size_t mainRamSize = 0x10000;
    static constexpr std::size_t extendedRamBankSize = 0x8000;
    static constexpr std::size_t extendedRamBankCount = 4;
    static constexpr std::size_t dictionaryBankSize = 0x4000;
    static constexpr std::size_t textRamSize = 0x1000;
    static constexpr unsigned mainRamBank = GraphicsDisplay::planeCount;
    static constexpr std::size_t graphicsRamSize = GraphicsDisplay::planeCount *
        GraphicsDisplay::planeSize;
    static constexpr std::uint16_t graphicsBase = 0xC000;
    using GraphicsBytes = std::array<std::uint8_t, GraphicsDisplay::planeCount>;

    struct MemoryRead {
        std::uint8_t data;
        bool ordinary;
    };

    std::size_t ramIndex(std::uint16_t address) const;
    MemoryRead readMemory(std::uint16_t address) const;
    bool isAluAddress(std::uint16_t address) const;
    static std::size_t graphicsIndex(std::uint16_t address, unsigned plane);
    GraphicsBytes graphicsBytes(std::uint16_t address) const;
    std::uint8_t compareGraphics(const GraphicsBytes& bytes) const;
    void writeGraphics(std::uint16_t address, std::uint8_t data);
    std::uint8_t readPort(std::uint8_t port);
    void writePort(std::uint8_t port, std::uint8_t data);
    void writeCalendarControl(std::uint8_t data);
    Tick calendarSeconds() const;
    void setCalendarTime();
    std::uint8_t readKeyboard(std::uint8_t row) const;
    void scheduleVideoRow();
    std::uint8_t interruptVector() const;
    void stepCpu();

    static constexpr Tick timerPeriod = ticksPerSecond / 600;
    static constexpr Tick subCpuPeriod = 2;
    static_assert(ticksPerSecond % 600 == 0);

    RomImages roms_;
    std::array<std::uint8_t, mainRamSize + graphicsRamSize + textRamSize> ram_{};
    std::vector<std::uint8_t> extendedRam_;
    z80_t cpu_{};
    std::uint64_t pins_;
    const Tick ticksPerTState_;
    const BasicMode mode_;
    const TextRows textRows_;
    const bool memoryWait_;
    const bool diskBoot_;
    const bool dictionaryAvailable_;
    const bool supports2Hd_;
    Tick now_ = 0;
    Tick nextCpuTick_;
    Tick nextSubCpuTick_ = subCpuPeriod;
    std::optional<std::uint8_t> delayedRead_;
    std::uint8_t memoryControl_ = 0x31;
    std::uint8_t modeControl_ = 0x80;
    std::uint8_t textWindow_ = 0x80;
    std::uint8_t expansionSelect_ = 0xFF;
    std::uint8_t extendedRamControl_ = 0;
    std::uint8_t extendedRamBank_ = 0;
    std::array<std::uint16_t, 2> kanjiAddress_{};
    std::uint8_t dictionaryBank_ = 0;
    bool dictionarySelected_ = false;
    std::uint64_t calendarShift_ = 0;
    Tick calendarBaseSeconds_ = 0;
    Tick calendarBaseTick_ = 0;
    std::uint8_t calendarData_ = 0;
    std::uint8_t calendarControl_ = 0;
    std::uint8_t calendarSerialCommand_ = 0;
    unsigned calendarWeekdayOffset_ = 0;
    bool calendarShiftEnabled_ = false;
    bool calendarSerialMode_ = false;
    bool calendarHeld_ = false;
    unsigned graphicsBank_ = mainRamBank;
    std::uint8_t aluOperation_ = 0x77;
    std::uint8_t aluControl_ = 0;
    GraphicsBytes aluLatch_{};
    TextDisplay display_;
    GraphicsDisplay graphics_;
    DiskSubsystem disk_;
    Sound sound_;
    bool muted_ = false;
    Tick nextVideoTick_ = 0;
    Tick videoRemainder_ = 0;
    Tick nextTimerTick_ = timerPeriod;
    std::uint8_t interruptThreshold_ = 0;
    std::uint8_t interruptEnable_ = 0;
    std::uint8_t interruptPending_ = 0;
    std::array<std::uint8_t, 0x0F> keys_{};
};

} // namespace ace88
