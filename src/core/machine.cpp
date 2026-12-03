#include "machine.h"

#include <algorithm>
#include <chrono>
#include <limits>

namespace ace88 {
namespace {

constexpr std::uint8_t unmappedData = 0xFF;
constexpr std::uint8_t allRam = 0x02;
constexpr std::uint8_t nBasic = 0x04;
constexpr std::uint8_t extendedRamRead = 0x01;
constexpr std::uint8_t extendedRamWrite = 0x10;
constexpr std::uint8_t extendedRamAccess = extendedRamRead | extendedRamWrite;
constexpr std::uint8_t useMainRamForText = 0x10;
constexpr std::uint8_t analogPalette = 0x20;
constexpr std::uint8_t extendedGraphics = 0x40;
constexpr std::uint8_t aluAccess = 0x80;
constexpr std::uint8_t vrtcRequest = 0x02;
constexpr std::uint8_t timerRequest = 0x01;
constexpr Machine::Tick textDmaTStatesPerByte = 6; // FH throughput, provisional for FA.
constexpr auto calendarEpoch = std::chrono::sys_days{std::chrono::year{2000}/1/1};
constexpr auto gregorianCycle = std::chrono::days{146097};

} // namespace

Machine::Machine(MachineConfig config, const RomImages& roms)
    : roms_(roms),
      extendedRam_(config.model == MachineModel::Ma ? extendedRamBankCount * extendedRamBankSize : 0),
      pins_(z80_init(&cpu_)),
      ticksPerTState_(config.clock == CpuClock::MHz4 ? 2 : 1),
      mode_(config.mode),
      textRows_(config.textRows),
      memoryWait_(config.clock == CpuClock::MHz4 && config.memoryWait),
      diskBoot_(config.diskBoot),
      dictionaryAvailable_(config.model == MachineModel::Ma && bool(roms_.dictionary)),
      supports2Hd_(config.model == MachineModel::Ma && roms_.disk &&
                   std::holds_alternative<DiskSubsystem::MaRom>(*roms_.disk)),
      nextCpuTick_(ticksPerTState_),
      display_(config.monitor),
      disk_(config.diskBoot, supports2Hd_),
      sound_(config.sound, roms_.rhythm ? &*roms_.rhythm : nullptr)
{
    scheduleVideoRow();
}

void Machine::preserveExtendedRamFrom(const Machine& previous)
{
    if (!extendedRam_.empty() && !previous.extendedRam_.empty()) {
        std::ranges::copy(previous.extendedRam_, extendedRam_.begin());
    }
}

void Machine::runUntil(Tick deadline, std::vector<StereoSample>* audio)
{
    std::span<const std::uint8_t> diskRom;
    if (roms_.disk) {
        diskRom = std::visit([](const auto& rom) { return std::span<const std::uint8_t>(rom); }, *roms_.disk);
        if (!supports2Hd_) {
            diskRom = diskRom.first<std::tuple_size_v<DiskSubsystem::FaRom>>();
        }
    }
    while (now_ < deadline) {
        const auto subCpuDeadline = !diskRom.empty() ? nextSubCpuTick_ :
            std::numeric_limits<Tick>::max();
        const auto audioDeadline = sound_.nextEvent();
        // Absolute deadlines avoid updating every device counter at each CPU tick.
        const auto cpuOrEnd = std::min(deadline, nextCpuTick_);
        const auto videoOrTimer = std::min(nextVideoTick_, nextTimerTick_);
        const auto subCpuOrAudio = std::min(subCpuDeadline, audioDeadline);
        now_ = std::min(std::min(cpuOrEnd, videoOrTimer), subCpuOrAudio);

        if (now_ == nextVideoTick_) {
            const auto ram = std::span(ram_);
            const auto mainRam = ram.first<mainRamSize>();
            const bool v1s = mode_ == BasicMode::V1S;
            const auto dmaTextRam = v1s ? mainRam.last<textRamSize>() : ram.last<textRamSize>();
            const auto row = display_.stepRow(mainRam, dmaTextRam, roms_.font ? &*roms_.font : nullptr);
            if (v1s && ticksPerTState_ == 2) {
                nextCpuTick_ += row.transferredBytes * textDmaTStatesPerByte * ticksPerTState_;
            }
            if (row.vrtcStarted) {
                graphics_.captureFrame(ram.subspan<mainRamSize, graphicsRamSize>(), display_,
                                       memoryControl_, (modeControl_ & analogPalette) != 0);
                interruptPending_ |= interruptEnable_ & vrtcRequest;
            }
            scheduleVideoRow();
        }
        if (now_ == nextTimerTick_) {
            interruptPending_ |= interruptEnable_ & timerRequest;
            nextTimerTick_ = now_ + timerPeriod;
        }
        if (now_ == audioDeadline) {
            StereoSample sample{};
            if (sound_.step(now_, sample) && audio) {
                audio->push_back(muted_ ? StereoSample{} : sample);
            }
        }
        if (now_ == nextCpuTick_) {
            nextCpuTick_ = now_ + ticksPerTState_;
            stepCpu();
        }
        if (!diskRom.empty() && now_ == nextSubCpuTick_) {
            nextSubCpuTick_ = now_ + subCpuPeriod;
            disk_.step(diskRom);
        }
    }
}

bool Machine::mountD88(unsigned drive, std::span<const std::uint8_t> image, unsigned imageNumber)
{
    return disk_.mount(drive, image, imageNumber);
}

bool Machine::mountD88(const std::array<std::span<const std::uint8_t>, 2>& images)
{
    return disk_.mount(images);
}

bool Machine::ejectD88(unsigned drive)
{
    return disk_.eject(drive);
}

std::span<const std::uint8_t> Machine::diskImage(unsigned drive) const
{
    return disk_.image(drive);
}

void Machine::scheduleVideoRow()
{
    const auto clocks = display_.rowClocks() * ticksPerSecond + videoRemainder_;
    nextVideoTick_ = now_ + clocks / display_.pixelClock();
    videoRemainder_ = clocks % display_.pixelClock();
}

bool Machine::setKey(Tick time, unsigned row, unsigned bit, bool pressed)
{
    if (time < now_ || row >= keys_.size() || bit >= 8) {
        return false;
    }
    runUntil(time);
    const auto mask = static_cast<std::uint8_t>(1u << bit);
    if (pressed) {
        keys_[row] |= mask;
    } else {
        keys_[row] &= ~mask;
    }
    return true;
}

std::uint8_t Machine::peek(std::uint16_t address) const
{
    if (isAluAddress(address)) {
        return compareGraphics(graphicsBytes(address));
    }
    return readMemory(address).data;
}

bool Machine::isAluAddress(std::uint16_t address) const
{
    return address >= graphicsBase && (modeControl_ & extendedGraphics) &&
           (aluControl_ & aluAccess);
}

std::size_t Machine::graphicsIndex(std::uint16_t address, unsigned plane)
{
    return mainRamSize + plane * GraphicsDisplay::planeSize + (address - graphicsBase);
}

Machine::GraphicsBytes Machine::graphicsBytes(std::uint16_t address) const
{
    GraphicsBytes bytes;
    for (unsigned plane = 0; plane < bytes.size(); ++plane) {
        bytes[plane] = ram_[graphicsIndex(address, plane)];
    }
    return bytes;
}

std::uint8_t Machine::compareGraphics(const GraphicsBytes& bytes) const
{
    std::uint8_t matches = 0xFF;
    for (unsigned plane = 0; plane < bytes.size(); ++plane) {
        const auto wanted = (aluControl_ & (1u << plane)) ? 0x00u : 0xFFu;
        matches &= static_cast<std::uint8_t>(bytes[plane] ^ wanted);
    }
    return matches;
}

void Machine::writeGraphics(std::uint16_t address, std::uint8_t data)
{
    switch ((aluControl_ >> 4) & 3) {
    case 0:
        for (unsigned plane = 0; plane < GraphicsDisplay::planeCount; ++plane) {
            auto& destination = ram_[graphicsIndex(address, plane)];
            const auto operation = (aluOperation_ >> plane) & 0x11;
            switch (operation) {
            case 0x00: destination &= static_cast<std::uint8_t>(~data); break;
            case 0x01: destination |= data; break;
            case 0x10: destination ^= data; break;
            case 0x11: break;
            }
        }
        break;
    case 1:
        for (unsigned plane = 0; plane < aluLatch_.size(); ++plane) {
            ram_[graphicsIndex(address, plane)] = aluLatch_[plane];
        }
        break;
    case 2:
        ram_[graphicsIndex(address, 0)] = aluLatch_[1]; // Red to blue.
        break;
    case 3:
        ram_[graphicsIndex(address, 1)] = aluLatch_[0]; // Blue to red.
        break;
    }
}

std::size_t Machine::ramIndex(std::uint16_t address) const
{
    if (address >= graphicsBase) {
        if (graphicsBank_ != mainRamBank) {
            return graphicsIndex(address, graphicsBank_);
        }
        if (address >= 0xF000 && mode_ != BasicMode::V1S && !(modeControl_ & useMainRamForText)) {
            return mainRamSize + graphicsRamSize + (address - 0xF000);
        }
    }

    if (address >= 0x8000 && address < 0x8400 && !(memoryControl_ & (allRam | nBasic))) {
        return static_cast<std::uint16_t>((textWindow_ << 8) + (address - 0x8000));
    }
    return address;
}

Machine::MemoryRead Machine::readMemory(std::uint16_t address) const
{
    if (address < extendedRamBankSize && (extendedRamControl_ & extendedRamRead)) {
        if (extendedRamBank_ >= extendedRamBankCount) {
            return {unmappedData, true};
        }
        return {extendedRam_[extendedRamBank_ * extendedRamBankSize + address], true};
    }
    if (address < 0x8000 && !(memoryControl_ & allRam)) {
        if (memoryControl_ & nBasic) {
            return {roms_.n ? (*roms_.n)[address] : unmappedData, true};
        }
        if (address >= 0x6000 && !(expansionSelect_ & 1)) {
            const auto& bank = roms_.expansion[modeControl_ & 3];
            return {bank ? (*bank)[address - 0x6000] : unmappedData, true};
        }
        return {roms_.n88 ? (*roms_.n88)[address] : unmappedData, true};
    }

    if (address >= graphicsBase && graphicsBank_ == mainRamBank && dictionarySelected_) {
        return {(*roms_.dictionary)[dictionaryBank_ * dictionaryBankSize + (address - graphicsBase)], true};
    }
    const auto index = ramIndex(address);
    return {ram_[index], index < mainRamSize};
}

std::uint8_t Machine::readKeyboard(std::uint8_t row) const
{
    auto pressed = keys_[row];
    switch (row) {
    case 0x01:
        if (keys_[0x0E] & 0x03) {
            pressed |= 0x80; // Either RETURN.
        }
        break;
    case 0x08:
        if ((keys_[0x0E] & 0x0C) || (keys_[0x0C] & 0x5F)) {
            pressed |= 0x40; // Either SHIFT, F6–F10 or INS.
        }
        if (keys_[0x0C] & 0xE0) {
            pressed |= 0x08; // BS, INS or DEL.
        }
        break;
    case 0x09:
        pressed |= static_cast<std::uint8_t>((keys_[0x0C] & 0x1F) << 1);
        if (keys_[0x0D] & 0x03) {
            pressed |= 0x40; // Conversion or decision keys also act as SPACE.
        }
        break;
    }
    return static_cast<std::uint8_t>(~pressed);
}

std::uint8_t Machine::readPort(std::uint8_t port)
{
    if (port >= 0xFC) {
        return disk_.readHostPort(port);
    }
    if (port < keys_.size()) {
        return readKeyboard(port);
    }
    if (port >= 0x60 && port <= 0x68) {
        return display_.readDma(port - 0x60);
    }
    switch (port) {
    case 0x30:
        return textRows_ == TextRows::Rows20 ? 0xCB : 0xC3; // Bit 3 selects 20 rows at BASIC startup.
    case 0x31:
        return static_cast<std::uint8_t>(0x39 | (mode_ != BasicMode::V2 ? 0x80 : 0) |
                                        (mode_ != BasicMode::V1S ? 0x40 : 0));
    case 0x32:
        return modeControl_;
    case 0x40:
        return static_cast<std::uint8_t>(0xC0 | (diskBoot_ ? 0 : 0x08) |
                                        (calendarShiftEnabled_ && (calendarShift_ & 1) ? 0x10 : 0) |
                                        (display_.inVrtc() ? 0x20 : 0) |
                                        (display_.highResolution() ? 0 : 0x02));
    case 0x44:
    case 0x45:
    case 0x46:
    case 0x47:
    case 0xA8:
    case 0xA9:
    case 0xAC:
    case 0xAD:
        return sound_.read(now_, port);
    case 0x51:
        return display_.readStatus();
    case 0x5C: {
        const auto selected = graphicsBank_ == mainRamBank ? 0 : 1 << graphicsBank_;
        return static_cast<std::uint8_t>(0xF8 | selected);
    }
    case 0x6E:
        return ticksPerTState_ == 2 ? 0x90 : 0x10;
    case 0x70:
        return textWindow_;
    case 0x71:
        return expansionSelect_;
    case 0xE2:
        return static_cast<std::uint8_t>(unmappedData ^ extendedRamControl_);
    case 0xE3:
        return !extendedRam_.empty() && extendedRamBank_ < extendedRamBankCount ?
            static_cast<std::uint8_t>(0xF0 | extendedRamBank_) : unmappedData;
    case 0xE8:
    case 0xE9:
    case 0xEC:
    case 0xED: {
        const bool secondLevel = port >= 0xEC;
        const auto& rom = secondLevel ? roms_.kanji2 : roms_.kanji1;
        const auto offset = 2u * kanjiAddress_[secondLevel] + ((port & 1u) ^ 1u);
        return rom ? (*rom)[offset] : unmappedData;
    }
    default:
        return unmappedData;
    }
}

void Machine::writePort(std::uint8_t port, std::uint8_t data)
{
    if (port >= 0xFC) {
        disk_.writeHostPort(port, data);
        return;
    }
    if (port >= 0x60 && port <= 0x68) {
        display_.writeDma(port - 0x60, data);
        return;
    }
    if (port >= 0x54 && port <= 0x5B) {
        graphics_.writePalette(port - 0x54, data, (modeControl_ & analogPalette) != 0);
        return;
    }
    switch (port) {
    case 0x10:
        calendarData_ = data;
        break;
    case 0x30:
        display_.setWide(!(data & 1));
        break;
    case 0x31:
        if (((memoryControl_ ^ data) & GraphicsDisplay::displayControlMask) && !display_.inVrtc()) {
            // Count back from the current character-row deadline to the next
            // raster boundary strictly after this CPU bus write.
            const auto clocks = (nextVideoTick_ - now_ - 1) * display_.pixelClock() + videoRemainder_;
            const auto remainingRasters = clocks / (display_.rasterClocks() * ticksPerSecond);
            graphics_.latchBeforeRaster(display_.rasterAtRowEnd() -
                                           static_cast<unsigned>(remainingRasters), memoryControl_);
        }
        memoryControl_ = data;
        break;
    case 0x32:
        modeControl_ = data;
        sound_.write(now_, port, data);
        if (data & extendedGraphics) {
            graphicsBank_ = mainRamBank;
        }
        break;
    case 0x40:
        writeCalendarControl(data);
        sound_.write(now_, port, data);
        break;
    case 0x44:
    case 0x45:
    case 0x46:
    case 0x47:
    case 0xA8:
    case 0xA9:
    case 0xAA:
    case 0xAC:
    case 0xAD:
        sound_.write(now_, port, data);
        break;
    case 0x34:
        aluOperation_ = data;
        break;
    case 0x35:
        aluControl_ = data;
        break;
    case 0x50:
    case 0x51:
        if (display_.writeCrtc(port, data)) {
            graphics_.restartRaster();
            videoRemainder_ = 0;
            scheduleVideoRow();
        }
        break;
    case 0x52:
        graphics_.setDigitalBackground(data);
        break;
    case 0x53:
        graphics_.setPlaneMask(data);
        display_.setHidden((data & 1) != 0);
        break;
    case 0x5C:
    case 0x5D:
    case 0x5E:
    case 0x5F:
        if (!(modeControl_ & extendedGraphics)) {
            graphicsBank_ = port - 0x5C;
        }
        break;
    case 0x70:
        textWindow_ = data;
        break;
    case 0x71:
        expansionSelect_ = data;
        break;
    case 0x78:
        ++textWindow_;
        break;
    case 0xE2:
        if (!extendedRam_.empty()) {
            extendedRamControl_ = data & extendedRamAccess;
        }
        break;
    case 0xE3:
        if (!extendedRam_.empty()) {
            extendedRamBank_ = data & 0x0F;
        }
        break;
    case 0xE4:
        // SGS bypasses the level comparison. Eight is above every IRQ level.
        interruptThreshold_ = (data & 0x08) ? 8 : (data & 0x07);
        break;
    case 0xE6:
        interruptEnable_ = data & (vrtcRequest | timerRequest);
        interruptPending_ &= interruptEnable_;
        break;
    case 0xE8:
    case 0xE9:
    case 0xEC:
    case 0xED: {
        auto& address = kanjiAddress_[port >= 0xEC];
        const unsigned shift = 8u * (port & 1u);
        address = static_cast<std::uint16_t>((address & ~(0xFFu << shift)) | (unsigned(data) << shift));
        break;
    }
    case 0xF0:
        if (dictionaryAvailable_) {
            dictionaryBank_ = data & 0x1F;
        }
        break;
    case 0xF1:
        dictionarySelected_ = dictionaryAvailable_ && !(data & 1);
        break;
    }
}

void Machine::writeCalendarControl(std::uint8_t data)
{
    const auto rising = data & ~calendarControl_;
    calendarControl_ = data;
    if (rising & 0x02) {
        if (calendarHeld_) {
            calendarBaseTick_ = now_;
            calendarHeld_ = false;
        }
        const auto parallelCommand = calendarData_ & 7;
        calendarSerialMode_ = parallelCommand == 7;
        const auto command = calendarSerialMode_ ? calendarSerialCommand_ : parallelCommand;
        calendarShiftEnabled_ = command == 1;
        if (command == 2) {
            setCalendarTime();
        } else if (command == 3) {
            using namespace std::chrono;
            const auto elapsed = seconds{calendarSeconds()};
            const auto wholeDays = floor<days>(elapsed);
            const auto day = calendarEpoch + wholeDays % gregorianCycle;
            const year_month_day date{day};
            const hh_mm_ss time{elapsed - wholeDays};
            const auto bcd = [](unsigned value) -> std::uint64_t {
                return (value / 10) * 16 + value % 10;
            };
            calendarShift_ = bcd(static_cast<unsigned>(time.seconds().count())) |
                (bcd(static_cast<unsigned>(time.minutes().count())) << 8) |
                (bcd(static_cast<unsigned>(time.hours().count())) << 16) |
                (bcd(unsigned(date.day())) << 24) |
                (std::uint64_t{unsigned(date.month())} << 36) |
                (std::uint64_t{weekday{day + days{calendarWeekdayOffset_}}.c_encoding()} << 32) |
                (bcd(static_cast<unsigned>(int(date.year()) % 100)) << 40);
        }
    } else if (rising & 0x04) {
        const auto input = (calendarData_ >> 3) & 1u;
        if (calendarShiftEnabled_) {
            if (calendarSerialMode_) {
                calendarShift_ = (calendarShift_ >> 1) | (std::uint64_t{calendarSerialCommand_ & 1u} << 47);
            } else {
                calendarShift_ = ((calendarShift_ >> 1) & ((std::uint64_t{1} << 39) - 1)) |
                    (std::uint64_t{input} << 39);
            }
        }
        calendarSerialCommand_ = static_cast<std::uint8_t>((calendarSerialCommand_ >> 1) | (input << 3));
    }
}

Machine::Tick Machine::calendarSeconds() const
{
    return calendarBaseSeconds_ + (now_ - calendarBaseTick_) / ticksPerSecond;
}

void Machine::setCalendarTime()
{
    using namespace std::chrono;
    const auto bcd = [this](unsigned shift) {
        const auto units = static_cast<unsigned>((calendarShift_ >> shift) & 0xF);
        const auto tens = static_cast<unsigned>((calendarShift_ >> (shift + 4)) & 0xF);
        return units < 10 && tens < 10 ? tens * 10 + units : 100u;
    };
    const auto minute = bcd(8);
    const auto second = bcd(0);
    const auto hour = bcd(16);
    const auto wday = static_cast<unsigned>((calendarShift_ >> 32) & 0xF);
    const auto monthNumber = static_cast<unsigned>((calendarShift_ >> 36) & 0xF);
    const auto yearNumber = calendarSerialMode_ ? bcd(40) : 0;
    if (hour >= 24 || minute >= 60 || second >= 60 || wday >= 7 || yearNumber >= 100) {
        return;
    }
    const auto current = calendarEpoch + floor<days>(seconds{calendarSeconds()}) % gregorianCycle;
    const auto date = (calendarSerialMode_ ? year{2000 + static_cast<int>(yearNumber)} :
        year_month_day{current}.year()) / month{monthNumber} / day{bcd(24)};
    if (!date.ok()) {
        return;
    }
    const auto newDay = sys_days{date};
    calendarBaseSeconds_ = static_cast<Tick>(
        duration_cast<seconds>(newDay - calendarEpoch + hours{hour} + minutes{minute} + seconds{second}).count());
    calendarWeekdayOffset_ = (wday + 7 - weekday{newDay}.c_encoding()) % 7;
    calendarBaseTick_ = now_;
    calendarHeld_ = true;
}

std::uint8_t Machine::interruptVector() const
{
    if (interruptThreshold_ > 1 && (interruptPending_ & vrtcRequest)) {
        return 0x02;
    }
    if (interruptThreshold_ > 2 && (interruptPending_ & timerRequest)) {
        return 0x04;
    }
    if (interruptThreshold_ > 4 && sound_.interruptPending()) {
        return 0x08;
    }
    return unmappedData;
}

void Machine::stepCpu()
{
    if (delayedRead_) {
        Z80_SET_DATA(pins_, *delayedRead_);
        delayedRead_.reset();
        return;
    }

    const auto vector = interruptVector();
    pins_ = z80_tick(&cpu_, (pins_ & ~Z80_INT) | (vector != unmappedData ? Z80_INT : 0));
    const auto address = Z80_GET_ADDR(pins_);
    if (pins_ & Z80_MREQ) {
        if (pins_ & Z80_RD) {
            if (isAluAddress(address)) {
                aluLatch_ = graphicsBytes(address);
                Z80_SET_DATA(pins_, compareGraphics(aluLatch_));
            } else {
                const auto access = readMemory(address);
                const bool v1sFetch = ticksPerTState_ == 2 && mode_ == BasicMode::V1S &&
                    (pins_ & Z80_M1);
                if (access.ordinary && (memoryWait_ || v1sFetch)) {
                    // Operand reads can sample WAIT before the core publishes MREQ/RD.
                    delayedRead_ = access.data;
                } else {
                    Z80_SET_DATA(pins_, access.data);
                }
            }
        } else if (pins_ & Z80_WR) {
            const auto data = Z80_GET_DATA(pins_);
            if (isAluAddress(address)) {
                writeGraphics(address, data);
            } else if (address < extendedRamBankSize && (extendedRamControl_ & extendedRamWrite)) {
                if (extendedRamBank_ < extendedRamBankCount) {
                    extendedRam_[extendedRamBank_ * extendedRamBankSize + address] = data;
                }
            } else {
                ram_[ramIndex(address)] = data;
            }
        }
    } else if (pins_ & Z80_IORQ) {
        const auto port = static_cast<std::uint8_t>(address);
        if (pins_ & Z80_M1) {
            Z80_SET_DATA(pins_, vector);
            if (vector != unmappedData) {
                if (vector == 0x08) {
                    sound_.acknowledge();
                } else {
                    interruptPending_ &= ~(vector == 0x02 ? vrtcRequest : timerRequest);
                }
                interruptThreshold_ = 0;
            }
        } else if (pins_ & Z80_RD) {
            Z80_SET_DATA(pins_, readPort(port));
        } else if (pins_ & Z80_WR) {
            writePort(port, Z80_GET_DATA(pins_));
        }
    }
}

} // namespace ace88
