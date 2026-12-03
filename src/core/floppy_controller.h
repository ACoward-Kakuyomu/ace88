#pragma once

#include "d88.h"

namespace ace88 {

class FloppyController {
public:
    explicit FloppyController(bool supports2Hd = false) : supports2Hd_(supports2Hd) {}
    bool mount(unsigned drive, std::span<const std::uint8_t> image, unsigned imageNumber);
    bool mount(const std::array<std::span<const std::uint8_t>, 2>& images);
    bool eject(unsigned drive);
    std::span<const std::uint8_t> image(unsigned drive) const;

    void tick(); // One sub CPU T-state, before the CPU uses the bus.
    bool irq() const { return resultIrq_ || byteDeadline_.has_value() || completedSeeks_ != 0; }
    std::uint8_t status() const;
    std::uint8_t readData();
    void writeData(std::uint8_t data);
    void terminalCount();
    void setMotors(std::uint8_t data);
    void setDriveMode(std::uint8_t data);

private:
    enum class Phase { Idle, Command, Read, Write, Scan, Format, SectorEnd, Result };

    struct Drive {
        std::optional<D88Image> media;
        bool motor = false;
        std::array<std::size_t, D88Image::heads> nextId{};
    };

    struct Seek {
        std::uint8_t cylinder = 0;
        std::uint8_t target = 0;
        std::optional<std::uint64_t> due;
        std::uint8_t completion = 0;
    };

    bool ready(unsigned unit) const;
    bool highDensity(unsigned unit) const;
    bool matchesMedia() const;
    bool canChangeMedia(unsigned drive) const;
    void completeSeeks();
    void insert(unsigned drive, D88Image media);
    bool transferring() const;
    std::uint8_t unitStatus() const;
    void execute();
    void readId();
    void beginDiagnostic();
    void beginDiagnosticField();
    bool readingDiagnostic() const;
    void beginSector();
    void beginFormat();
    void finishFormat();
    void requestByte();
    void acceptByte();
    void missByte();
    std::size_t sectorDataSize() const;
    void transferredByte();
    void writeSector();
    std::uint8_t scanStatus() const;
    bool lastSector() const;
    bool advanceSector();
    void advanceId();
    void result(std::span<const std::uint8_t> bytes, bool interrupt);
    void finish(std::uint8_t st0, std::uint8_t st1 = 0, std::uint8_t st2 = 0);

    const bool supports2Hd_;
    std::uint8_t driveMode_ = 0;
    std::array<Drive, 2> drives_;
    std::array<Seek, 4> seeks_;
    std::uint64_t cycle_ = 0;
    std::optional<std::uint64_t> nextSeekDue_;
    unsigned completedSeeks_ = 0;
    Phase phase_ = Phase::Idle;
    std::array<std::uint8_t, 9> command_{};
    unsigned commandLength_ = 0;
    unsigned commandCount_ = 0;
    std::array<std::uint8_t, 7> results_{};
    std::size_t resultLength_ = 0;
    std::size_t resultIndex_ = 0;
    bool resultIrq_ = false;
    unsigned stepRate_ = 16; // In nominal 2 ms units.
    bool nonDma_ = false;

    unsigned unit_ = 0;
    unsigned head_ = 0;
    SectorId id_;
    bool writing_ = false;
    D88Image::Sector sector_{};
    std::size_t sectorIndex_ = 0;
    bool sectorControlMark_ = false;
    bool scanSkipped_ = false;
    bool scanEqual_ = false;
    bool scanMatches_ = false;
    std::vector<std::uint8_t> writeBuffer_;
    std::vector<std::uint8_t> diagnosticTrack_;
    std::vector<std::size_t> diagnosticOffsets_;
    std::size_t diagnosticField_ = 0;
    std::size_t diagnosticSize_ = 0;
    std::uint8_t diagnosticSt1_ = 0, diagnosticSt2_ = 0;
    std::size_t dataIndex_ = 0;
    std::optional<std::uint64_t> transferDue_;
    std::optional<std::uint64_t> byteDeadline_;
    unsigned byteCycles_ = 128;
    unsigned responseCycles_ = 104;
};

} // namespace ace88
