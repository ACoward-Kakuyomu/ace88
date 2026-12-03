#include "floppy_controller.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace ace88 {
namespace {

constexpr std::uint8_t rqm = 0x80;
constexpr std::uint8_t dio = 0x40;
constexpr std::uint8_t exm = 0x20;
constexpr std::uint8_t commandBusy = 0x10;
constexpr std::uint8_t abnormal = 0x40;
constexpr std::uint8_t seekEnd = 0x20;
constexpr std::uint8_t equipmentCheck = 0x10;
constexpr std::uint8_t notReady = 0x08;
constexpr std::uint8_t noData = 0x04;
constexpr std::uint8_t notWritable = 0x02;
constexpr std::uint8_t overrun = 0x10;
constexpr std::uint8_t dataError = 0x20;
constexpr std::uint8_t missingAddressMark = 0x01;
constexpr std::uint8_t controlMark = 0x40;
constexpr std::uint8_t scanHit = 0x08;
constexpr std::uint8_t scanMiss = 0x04;
constexpr std::uint8_t endOfCylinder = 0x80;
constexpr std::uint8_t invalidCommand = 0x80;
constexpr std::uint8_t mfm = 0x40;
constexpr std::uint8_t skip = 0x20;
constexpr std::uint8_t multiTrack = 0x80;
constexpr std::uint8_t writeDeleted = 0x09;
constexpr std::uint8_t readDeleted = 0x0C;
constexpr std::uint8_t scanEqual = 0x11;
constexpr std::uint8_t scanLow = 0x19;
constexpr std::uint8_t scanHigh = 0x1D;
constexpr unsigned mfmByteCycles = 128; // 250 kbit/s at nominal 4 MHz.
constexpr unsigned mfmResponseCycles = 104; // 26 us at nominal 4 MHz.
constexpr std::uint64_t stepCycles = 8000;

constexpr bool isScan(std::uint8_t command)
{
    const auto code = command & 0x1F;
    return code == scanEqual || code == scanLow || code == scanHigh;
}

constexpr unsigned commandLength(std::uint8_t code)
{
    switch (code & 0x1F) {
    case 0x03:
    case 0x0F:
        return code < 0x20 ? 3 : 1;
    case 0x04:
    case 0x07:
        return code < 0x20 ? 2 : 1;
    case 0x05:
    case writeDeleted:
        return (code & skip) ? 1 : 9;
    case 0x06:
    case readDeleted:
    case scanEqual:
    case scanLow:
    case scanHigh:
        return 9;
    case 0x02:
        return (code & multiTrack) ? 1 : 9;
    case 0x0A:
        return (code & 0xA0) ? 1 : 2;
    case 0x0D:
        return (code & 0xA0) ? 1 : 6;
    default:
        return 1;
    }
}

} // namespace

bool FloppyController::mount(unsigned drive, std::span<const std::uint8_t> bytes, unsigned imageNumber)
{
    if (!canChangeMedia(drive)) {
        return false;
    }
    auto media = D88Image::parse(bytes, imageNumber);
    if (!media || (media->highDensity() && !supports2Hd_)) {
        return false;
    }
    insert(drive, std::move(*media));
    return true;
}

bool FloppyController::mount(const std::array<std::span<const std::uint8_t>, 2>& images)
{
    std::array<std::optional<D88Image>, 2> media;
    for (unsigned drive = 0; drive < media.size(); ++drive) {
        if (!images[drive].empty()) {
            if (!canChangeMedia(drive) || !(media[drive] = D88Image::parse(images[drive], 1)) ||
                (media[drive]->highDensity() && !supports2Hd_)) {
                return false;
            }
        }
    }
    for (unsigned drive = 0; drive < media.size(); ++drive) {
        if (media[drive]) {
            insert(drive, std::move(*media[drive]));
        }
    }
    return true;
}

void FloppyController::insert(unsigned drive, D88Image media)
{
    drives_[drive].media = std::move(media);
    drives_[drive].nextId.fill(0);
}

bool FloppyController::eject(unsigned drive)
{
    if (!canChangeMedia(drive)) {
        return false;
    }
    drives_[drive].media.reset();
    drives_[drive].nextId.fill(0);
    return true;
}

bool FloppyController::canChangeMedia(unsigned drive) const
{
    return drive < drives_.size() && !(transferring() && drive == unit_);
}

std::span<const std::uint8_t> FloppyController::image(unsigned drive) const
{
    if (drive >= drives_.size() || !drives_[drive].media) {
        return {};
    }
    return drives_[drive].media->bytes();
}

bool FloppyController::ready(unsigned unit) const
{
    return unit < drives_.size() && drives_[unit].motor && drives_[unit].media.has_value();
}

bool FloppyController::highDensity(unsigned unit) const
{
    return (driveMode_ & (1u << unit)) != 0;
}

bool FloppyController::matchesMedia() const
{
    return highDensity(unit_) == drives_[unit_].media->highDensity();
}

void FloppyController::setDriveMode(std::uint8_t data)
{
    if (supports2Hd_) {
        driveMode_ = data & 0x23;
    }
}

bool FloppyController::transferring() const
{
    return phase_ == Phase::Read || phase_ == Phase::Write || phase_ == Phase::Scan ||
           phase_ == Phase::Format || phase_ == Phase::SectorEnd;
}

std::uint8_t FloppyController::unitStatus() const
{
    return static_cast<std::uint8_t>(unit_ | (head_ << 2));
}

void FloppyController::completeSeeks()
{
    nextSeekDue_.reset();
    for (unsigned unit = 0; unit < seeks_.size(); ++unit) {
        auto& seek = seeks_[unit];
        if (seek.due != cycle_) {
            if (seek.due && (!nextSeekDue_ || *seek.due < *nextSeekDue_)) {
                nextSeekDue_ = seek.due;
            }
            continue;
        }
        seek.due.reset();
        auto st0 = static_cast<std::uint8_t>(seekEnd | unit);
        if (unit >= drives_.size()) {
            st0 |= abnormal | notReady;
        } else if (seek.target >= (highDensity(unit) ? D88Image::highDensityCylinders : D88Image::cylinders)) {
            st0 |= abnormal | equipmentCheck;
        } else {
            seek.cylinder = seek.target;
            drives_[unit].nextId.fill(0);
        }
        seek.completion = st0;
        completedSeeks_ |= 1u << unit;
    }
}

void FloppyController::tick()
{
    ++cycle_;
    if (nextSeekDue_ == cycle_) {
        completeSeeks();
    }
    if (byteDeadline_ == cycle_) {
        missByte();
    } else if (transferDue_ == cycle_) {
        transferDue_.reset();
        if (phase_ == Phase::Format && dataIndex_ == writeBuffer_.size()) {
            finishFormat();
        } else if (phase_ == Phase::SectorEnd) {
            if (readingDiagnostic()) {
                if (lastSector() || diagnosticField_ + 1 == diagnosticOffsets_.size()) {
                    finish(abnormal, diagnosticSt1_ | endOfCylinder, diagnosticSt2_);
                } else {
                    ++diagnosticField_;
                    advanceId();
                    beginDiagnosticField();
                }
            } else if (isScan(command_[0]) && scanMatches_) {
                finish(0, 0, scanStatus());
            } else if (sectorControlMark_) {
                finish(abnormal, 0, controlMark);
            } else if (advanceSector()) {
                beginSector();
            }
        }
        if (transferring()) {
            requestByte();
        }
    }
}

std::uint8_t FloppyController::status() const
{
    std::uint8_t value = phase_ == Phase::Idle ? 0 : commandBusy;
    for (unsigned unit = 0; unit < seeks_.size(); ++unit) {
        if (seeks_[unit].due) {
            value |= static_cast<std::uint8_t>(1u << unit);
        }
    }
    if (!transferring() || byteDeadline_) {
        value |= rqm;
    }
    if (transferring()) {
        value |= static_cast<std::uint8_t>(exm | ((writing_ || isScan(command_[0])) ? 0 : dio));
    } else if (phase_ == Phase::Result) {
        value |= dio;
    }
    return value;
}

std::uint8_t FloppyController::readData()
{
    if (phase_ == Phase::Result) {
        resultIrq_ = false;
        const auto byte = results_[resultIndex_++];
        if (resultIndex_ == resultLength_) {
            phase_ = Phase::Idle;
        }
        return byte;
    }
    if (phase_ == Phase::Read && byteDeadline_) {
        const auto byte = readingDiagnostic() ?
            diagnosticTrack_[(diagnosticOffsets_[diagnosticField_] + dataIndex_) % diagnosticTrack_.size()] :
            drives_[unit_].media->payload(sector_)[dataIndex_];
        transferredByte();
        return byte;
    }
    return 0xFF;
}

void FloppyController::writeData(std::uint8_t data)
{
    switch (phase_) {
    case Phase::Idle:
        commandLength_ = commandLength(data);
        commandCount_ = 0;
        phase_ = Phase::Command;
        [[fallthrough]];
    case Phase::Command:
        command_[commandCount_++] = data;
        if (commandCount_ == commandLength_) {
            execute();
        }
        break;
    case Phase::Write:
        if (byteDeadline_) {
            writeBuffer_[dataIndex_] = data;
            transferredByte();
        }
        break;
    case Phase::Scan:
        if (byteDeadline_) {
            const auto disk = drives_[unit_].media->payload(sector_)[dataIndex_];
            if (disk != 0xFF && data != 0xFF && disk != data) {
                const auto code = command_[0] & 0x1F;
                scanEqual_ = false;
                scanMatches_ &= code == scanLow ? disk < data : code == scanHigh && disk > data;
            }
            transferredByte();
        }
        break;
    case Phase::Format:
        if (byteDeadline_) {
            writeBuffer_[dataIndex_] = data;
            acceptByte();
        }
        break;
    default:
        break;
    }
}

void FloppyController::terminalCount()
{
    if (!transferring()) {
        return;
    }
    if (phase_ == Phase::Format) {
        if (dataIndex_ == writeBuffer_.size()) {
            finishFormat();
        } else {
            finish(abnormal, overrun);
        }
    } else if (readingDiagnostic()) {
        advanceId();
        finish(0, diagnosticSt1_, diagnosticSt2_);
    } else if (isScan(command_[0])) {
        finish(0, 0, scanStatus());
    } else if (sectorControlMark_) {
        finish(abnormal, 0, controlMark);
    } else if (dataIndex_ != 0) {
        if (phase_ == Phase::Write) {
            std::ranges::fill(std::span(writeBuffer_).subspan(dataIndex_), 0);
            writeSector();
        }
        const auto st0 = unitStatus();
        advanceId();
        result(std::array{st0, std::uint8_t{0}, std::uint8_t{0},
                          id_.cylinder, id_.head, id_.record, id_.sizeCode}, true);
    } else {
        finish(0);
    }
}

void FloppyController::setMotors(std::uint8_t data)
{
    for (unsigned unit = 0; unit < drives_.size(); ++unit) {
        drives_[unit].motor = (data & (1u << unit)) != 0;
    }
    if (transferring() && !ready(unit_)) {
        finish(abnormal | notReady);
    }
}

void FloppyController::execute()
{
    const auto code = command_[0] & 0x1F;
    if (commandLength_ == 1) {
        if (command_[0] == 0x08) {
            for (unsigned unit = 0; unit < seeks_.size(); ++unit) {
                const auto mask = 1u << unit;
                if (completedSeeks_ & mask) {
                    const auto& seek = seeks_[unit];
                    completedSeeks_ &= ~mask;
                    result(std::array{seek.completion, seek.cylinder}, false);
                    return;
                }
            }
        }
        result(std::array{invalidCommand}, false);
        return;
    }

    unit_ = command_[1] & 3;
    head_ = (command_[1] >> 2) & 1;
    auto& seek = seeks_[unit_];
    switch (code) {
    case 0x03: // Specify
        stepRate_ = 16 - (command_[1] >> 4);
        nonDma_ = (command_[2] & 1) != 0;
        phase_ = Phase::Idle;
        break;
    case 0x04: { // Sense Drive Status
        auto st3 = unitStatus();
        if (unit_ < drives_.size()) {
            st3 |= 0x08; // Two-sided drive.
            if (seek.cylinder == 0) {
                st3 |= 0x10;
            }
            if (ready(unit_)) {
                st3 |= 0x20;
            }
            if (drives_[unit_].media && drives_[unit_].media->writeProtected()) {
                st3 |= 0x40;
            }
        }
        result(std::array{st3}, false);
        break;
    }
    case 0x07: // Recalibrate
    case 0x0F: { // Seek
        seek.target = code == 0x07 ? 0 : command_[2];
        const auto steps = std::max(1, std::abs(seek.target - seek.cylinder));
        seek.due = cycle_ + steps * stepRate_ * stepCycles;
        // A replaced seek can leave an early wakeup. completeSeeks rechecks actual deadlines.
        if (!nextSeekDue_ || *seek.due < *nextSeekDue_) {
            nextSeekDue_ = seek.due;
        }
        completedSeeks_ &= ~(1u << unit_);
        phase_ = Phase::Idle;
        break;
    }
    case 0x0A: // Read ID
        readId();
        break;
    case 0x0D: // Format Track
        beginFormat();
        break;
    case 0x02: // Read Diagnostic
        id_ = {command_[2], command_[3], command_[4], command_[5]};
        beginDiagnostic();
        break;
    case 0x05: // Write Data
    case 0x06: // Read Data
    case writeDeleted:
    case readDeleted:
    case scanEqual:
    case scanLow:
    case scanHigh:
        writing_ = code == 0x05 || code == writeDeleted;
        scanSkipped_ = false;
        id_ = {command_[2], command_[3], command_[4], command_[5]};
        beginSector();
        break;
    }
    if (transferring()) {
        const unsigned encoding = command_[0] & mfm ? 1 : 2;
        const unsigned rate = driveMode_ & 0x20 ? 2 : 1;
        byteCycles_ = mfmByteCycles * encoding / rate;
        responseCycles_ = mfmResponseCycles * encoding / rate;
        // The first request follows an ID search, independently of the data cadence.
        transferDue_ = cycle_ + std::max(byteCycles_, mfmByteCycles);
    }
}

bool FloppyController::readingDiagnostic() const
{
    return (command_[0] & 0x1F) == 0x02;
}

void FloppyController::beginDiagnostic()
{
    if (!ready(unit_)) {
        finish(abnormal | notReady);
        return;
    }
    const auto& seek = seeks_[unit_];
    if (!nonDma_ || seek.due || !matchesMedia() || !(command_[0] & mfm) || id_.record > command_[6] ||
        id_.sizeCode > 6 || (id_.sizeCode == 0 && command_[8] < 128)) {
        finish(abnormal, noData);
        return;
    }
    const auto& media = *drives_[unit_].media;
    const auto track = media.track(seek.cylinder, head_);
    if (track.empty()) {
        finish(abnormal, missingAddressMark | noData);
        return;
    }
    if (track.size() > 255 || std::ranges::any_of(track, [](const auto& sector) {
            return sector.density != 0 || sector.size == 0 || sector.size > 8192;
        })) {
        finish(abnormal, noData);
        return;
    }

    // D88 records sector IDs and payloads, but does not record the gaps or CRC bytes.
    diagnosticTrack_.assign(80, 0x4E);
    diagnosticOffsets_.clear();
    const auto mark = [&](std::uint8_t sync, std::uint8_t addressMark) {
        diagnosticTrack_.insert(diagnosticTrack_.end(), 12, 0);
        const auto start = diagnosticTrack_.size();
        diagnosticTrack_.insert(diagnosticTrack_.end(), 3, sync);
        diagnosticTrack_.push_back(addressMark);
        return start;
    };
    const auto appendCrc = [&](std::size_t start, bool corrupt) {
        std::uint16_t crc = 0xFFFF;
        for (auto byte : std::span(diagnosticTrack_).subspan(start)) {
            crc ^= static_cast<std::uint16_t>(byte << 8);
            for (unsigned i = 0; i < 8; ++i) {
                crc = static_cast<std::uint16_t>((crc << 1) ^ ((crc & 0x8000) ? 0x1021 : 0));
            }
        }
        crc ^= static_cast<std::uint16_t>(corrupt);
        diagnosticTrack_.push_back(static_cast<std::uint8_t>(crc >> 8));
        diagnosticTrack_.push_back(static_cast<std::uint8_t>(crc));
    };
    mark(0xC2, 0xFC);
    diagnosticTrack_.insert(diagnosticTrack_.end(), 50, 0x4E);
    for (const auto& sector : track) {
        const auto idStart = mark(0xA1, 0xFE);
        const auto& [c, h, r, n] = sector.id;
        diagnosticTrack_.insert(diagnosticTrack_.end(), {c, h, r, n});
        appendCrc(idStart, sector.status == 0xA0);
        diagnosticTrack_.insert(diagnosticTrack_.end(), 22, 0x4E);
        const auto dataStart = mark(0xA1, sector.deleted ? 0xF8 : 0xFB);
        diagnosticOffsets_.push_back(diagnosticTrack_.size());
        const auto payload = media.payload(sector);
        diagnosticTrack_.insert(diagnosticTrack_.end(), payload.begin(), payload.end());
        appendCrc(dataStart, sector.status == 0xB0);
        const unsigned gap = n <= 1 ? 54 : n == 2 ? 84 : 116;
        diagnosticTrack_.insert(diagnosticTrack_.end(), gap, 0x4E);
    }
    const std::size_t bytesPerRevolution = (driveMode_ & 0x20 ? 500000 : 250000) * 60 /
        (8 * (highDensity(unit_) ? 360 : 300));
    diagnosticTrack_.resize(std::max(diagnosticTrack_.size(), bytesPerRevolution), 0x4E);
    diagnosticField_ = 0;
    diagnosticSize_ = 128u << id_.sizeCode;
    diagnosticSt1_ = diagnosticSt2_ = 0;
    writing_ = false;
    beginDiagnosticField();
}

void FloppyController::beginDiagnosticField()
{
    const auto& sector = drives_[unit_].media->track(seeks_[unit_].cylinder, head_)[diagnosticField_];
    if (id_ != sector.id) {
        diagnosticSt1_ |= noData;
    }
    if (sector.status == 0xA0 || sector.status == 0xB0 || sector.size != diagnosticSize_) {
        diagnosticSt1_ |= dataError;
    }
    if (sector.status == 0xB0 || sector.size != diagnosticSize_) {
        diagnosticSt2_ |= dataError;
    }
    if (sector.deleted) {
        diagnosticSt2_ |= controlMark;
    }
    dataIndex_ = 0;
    phase_ = Phase::Read;
}

void FloppyController::beginFormat()
{
    const auto& seek = seeks_[unit_];
    id_ = {seek.cylinder, static_cast<std::uint8_t>(head_), 0, command_[2]};
    const bool fm = !(command_[0] & mfm);
    if (!ready(unit_)) {
        finish(abnormal | notReady);
    } else if (drives_[unit_].media->writeProtected()) {
        finish(abnormal, notWritable);
    } else if (!nonDma_ || seek.due || !matchesMedia() || (fm && !highDensity(unit_)) ||
               (command_[2] == 0 && !fm) ||
               command_[2] > 3 || command_[3] == 0) {
        finish(abnormal, noData);
    } else {
        writing_ = true;
        dataIndex_ = 0;
        writeBuffer_.resize(4u * command_[3]);
        phase_ = Phase::Format;
    }
}

void FloppyController::finishFormat()
{
    std::array<SectorId, 255> ids;
    const auto count = command_[3];
    for (unsigned i = 0; i < count; ++i) {
        const auto* bytes = writeBuffer_.data() + i * 4;
        id_ = {bytes[0], bytes[1], bytes[2], bytes[3]};
        if (id_.sizeCode != command_[2]) {
            finish(abnormal, noData);
            return;
        }
        ids[i] = id_;
    }
    auto& drive = drives_[unit_];
    if (!drive.media->formatTrack(seeks_[unit_].cylinder, head_, std::span(ids).first(count), command_[5],
                                !(command_[0] & mfm))) {
        finish(abnormal, noData);
        return;
    }
    drive.nextId[head_] = 0;
    ++id_.record;
    finish(0);
}

void FloppyController::readId()
{
    const auto& seek = seeks_[unit_];
    id_ = {seek.cylinder, static_cast<std::uint8_t>(head_), 0, 0};
    if (!ready(unit_)) {
        finish(abnormal | notReady);
        return;
    }
    auto& drive = drives_[unit_];
    const auto track = drive.media->track(seek.cylinder, head_);
    if (track.empty() || seek.due || !matchesMedia() || (!(command_[0] & mfm) && !highDensity(unit_))) {
        finish(abnormal, noData);
        return;
    }
    auto& next = drive.nextId[head_];
    const auto density = command_[0] & mfm ? 0 : 0x40;
    for (std::size_t i = 0; i < track.size(); ++i) {
        const auto& sector = track[next];
        next = (next + 1) % track.size();
        if (sector.density == density && sector.status != 0xA0) {
            id_ = sector.id;
            finish(0);
            return;
        }
    }
    finish(abnormal, noData);
}

void FloppyController::beginSector()
{
    const bool scan = isScan(command_[0]);
    const bool wantedDeleted = (command_[0] & 0x1F) == readDeleted;
    if (!ready(unit_)) {
        finish(abnormal | notReady);
        return;
    }
    auto& drive = drives_[unit_];
    if (writing_ && drive.media->writeProtected()) {
        finish(abnormal, notWritable);
        return;
    }
    const auto& seek = seeks_[unit_];
    const auto extra = command_[8];
    if (!nonDma_ || seek.due || !matchesMedia() || (!(command_[0] & mfm) && !highDensity(unit_)) ||
        id_.record > command_[6] ||
        id_.sizeCode > 3 || (scan ? (extra != 1 && extra != 2) : (id_.sizeCode == 0 && extra < 128))) {
        finish(abnormal, noData);
        return;
    }
    do {
        const auto track = drive.media->track(seek.cylinder, head_);
        const auto density = command_[0] & mfm ? 0 : 0x40;
        const auto sector = std::ranges::find_if(track, [this, density](const auto& entry) {
            return entry.id == id_ && entry.density == density;
        });
        const auto skippedMark = scanSkipped_ ? controlMark : 0;
        if (sector == track.end()) {
            finish(abnormal, noData, skippedMark);
            return;
        }
        if (sector->status == 0xA0) {
            finish(abnormal, dataError, skippedMark);
            return;
        }
        sectorControlMark_ = !writing_ && (bool(sector->deleted) != wantedDeleted);
        if (sectorControlMark_ && (command_[0] & skip)) {
            scanSkipped_ = scan;
            continue;
        }
        if (scan && sectorControlMark_) {
            finish(abnormal, 0, controlMark);
            return;
        }
        if (!writing_ && sector->status == 0xB0) {
            finish(abnormal, dataError, dataError | skippedMark | (sectorControlMark_ ? controlMark : 0));
            return;
        }
        if ((sector->status && sector->status != 0xB0) || sector->size != (128u << id_.sizeCode)) {
            finish(abnormal, noData, skippedMark);
            return;
        }
        sector_ = *sector;
        sectorIndex_ = sector - track.begin();
        dataIndex_ = 0;
        if (writing_) {
            writeBuffer_.resize(sector_.size);
        }
        scanMatches_ = scanEqual_ = true;
        phase_ = scan ? Phase::Scan : writing_ ? Phase::Write : Phase::Read;
        return;
    } while (advanceSector());
}

void FloppyController::requestByte()
{
    byteDeadline_ = cycle_ + responseCycles_;
}

void FloppyController::acceptByte()
{
    // Keep the media cadence anchored to the start of this request.
    transferDue_ = *byteDeadline_ + (byteCycles_ - responseCycles_);
    byteDeadline_.reset();
    ++dataIndex_;
}

std::size_t FloppyController::sectorDataSize() const
{
    return readingDiagnostic() ? diagnosticSize_ : sector_.size;
}

void FloppyController::missByte()
{
    const bool finalDataByte = (phase_ == Phase::Read || phase_ == Phase::Write) &&
                               dataIndex_ + 1 == sectorDataSize();
    const auto st1 = finalDataByte ? 0 : overrun;
    if (readingDiagnostic()) {
        finish(abnormal, diagnosticSt1_ | st1, diagnosticSt2_);
    } else {
        const bool marked = phase_ == Phase::Scan ? scanSkipped_ :
                            phase_ == Phase::Read && sectorControlMark_;
        finish(abnormal, st1, marked ? controlMark : 0);
    }
}

void FloppyController::transferredByte()
{
    acceptByte();
    if (dataIndex_ == sectorDataSize()) {
        if (writing_) {
            writeSector();
        }
        if ((driveMode_ & 0x20) && lastSector() && !readingDiagnostic() && !isScan(command_[0])) {
            *transferDue_ += 2 * byteCycles_; // Finish the on-disk CRC before reporting EOT.
        }
        phase_ = Phase::SectorEnd;
    }
}

void FloppyController::writeSector()
{
    drives_[unit_].media->writeSector(seeks_[unit_].cylinder, head_, sectorIndex_, writeBuffer_,
                                     (command_[0] & 0x1F) == writeDeleted);
}

std::uint8_t FloppyController::scanStatus() const
{
    const auto match = !scanMatches_ || !dataIndex_ ? scanMiss : scanEqual_ ? scanHit : 0;
    return static_cast<std::uint8_t>(match | (scanSkipped_ ? controlMark : 0));
}

bool FloppyController::lastSector() const
{
    return id_.record == command_[6] && (!(command_[0] & multiTrack) || head_ != 0);
}

bool FloppyController::advanceSector()
{
    if (isScan(command_[0])) {
        const auto status = static_cast<std::uint8_t>(scanMiss | (scanSkipped_ ? controlMark : 0));
        if (lastSector()) {
            finish(0, 0, status);
            return false;
        }
        if (id_.record != command_[6] && id_.record + command_[8] > command_[6]) {
            finish(abnormal, endOfCylinder, status);
            return false;
        }
    } else if (lastSector()) {
        finish(abnormal, endOfCylinder);
        return false;
    }
    advanceId();
    return true;
}

void FloppyController::advanceId()
{
    if (id_.record != command_[6]) {
        id_.record += isScan(command_[0]) ? command_[8] : 1;
        return;
    }
    if (lastSector()) {
        ++id_.cylinder;
    } else {
        head_ = 1;
    }
    if (command_[0] & multiTrack) {
        id_.head ^= 1;
    }
    id_.record = 1;
}

void FloppyController::result(std::span<const std::uint8_t> bytes, bool interrupt)
{
    std::ranges::copy(bytes, results_.begin());
    resultIndex_ = 0;
    resultLength_ = bytes.size();
    resultIrq_ = interrupt;
    transferDue_.reset();
    byteDeadline_.reset();
    phase_ = Phase::Result;
}

void FloppyController::finish(std::uint8_t st0, std::uint8_t st1, std::uint8_t st2)
{
    result(std::array{static_cast<std::uint8_t>(st0 | unitStatus()), st1, st2,
                      id_.cylinder, id_.head, id_.record, id_.sizeCode}, true);
}

} // namespace ace88
