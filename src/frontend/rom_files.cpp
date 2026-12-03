#include "rom_files.h"

#include "localization.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <utility>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace ace88::frontend {
namespace {

constexpr std::size_t p88srShortSize = 0x16000;
constexpr std::size_t p88srFullSize = 0x1C000;
using RomNames = std::array<const char*, 2>;
constexpr RomNames diskNames{"disk.rom", "n88sub.rom"};
constexpr RomNames nBasicNames{"n80.rom", "n88n.rom"};
constexpr std::array expansionRoms{
    RomNames{"n88_0.rom", "n88ext0.rom"}, RomNames{"n88_1.rom", "n88ext1.rom"},
    RomNames{"n88_2.rom", "n88ext2.rom"}, RomNames{"n88_3.rom", "n88ext3.rom"}
};

[[noreturn]] void invalidFile(const std::filesystem::path& path, Message problem)
{
    const auto name = path.u8string();
    throw UiError(problem, std::string(name.begin(), name.end()));
}

template<typename Image>
void readFixed(const std::filesystem::path& path, Image& data)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        invalidFile(path, Message::OpenRomError);
    }
    if (!file.read(reinterpret_cast<char*>(data.data()), data.size()) ||
        file.peek() != std::char_traits<char>::eof() || file.bad()) {
        invalidFile(path, Message::ReadRomError);
    }
}

std::filesystem::path findNamedRom(const std::filesystem::path& directory, RomNames names)
{
    for (const auto* name : names) {
        const auto path = directory / name;
        std::error_code error;
        if (std::filesystem::exists(path, error) || error) {
            return path;
        }
    }
    return {};
}

template<typename Image>
bool readOptionalRom(const std::filesystem::path& directory, RomNames names, bool quasiFirst,
                     Image& image, std::string* diagnostics)
{
    if (quasiFirst && names[1]) {
        std::swap(names[0], names[1]);
    }
    for (const auto* name : names) {
        if (!name) {
            continue;
        }
        const auto path = directory / name;
        std::error_code error;
        if (!std::filesystem::exists(path, error) && !error) {
            continue;
        }
        try {
            readFixed(path, image);
            return true;
        } catch (const std::runtime_error& failure) {
            if (diagnostics) {
                *diagnostics += std::string("Ignoring optional ROM: ") + failure.what() + '\n';
            }
        }
    }
    return false;
}

std::vector<std::uint8_t> readBytes(const std::filesystem::path& path,
                                   std::uint64_t minimum, std::uint64_t maximum)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        invalidFile(path, Message::OpenImageError);
    }
    const std::streamoff length = file.tellg();
    if (length < 0 || std::uint64_t(length) < minimum || std::uint64_t(length) > maximum) {
        invalidFile(path, Message::ImageSizeError);
    }
    std::vector<std::uint8_t> data(static_cast<std::size_t>(length));
    if (!file.seekg(0).read(reinterpret_cast<char*>(data.data()), length)) {
        invalidFile(path, Message::ReadImageError);
    }
    return data;
}

void loadP88sr(const std::filesystem::path& path, RomImages& roms)
{
    const auto data = readBytes(path, p88srShortSize, p88srFullSize);
    if (data.size() != p88srShortSize && data.size() != p88srFullSize) {
        invalidFile(path, Message::P88srSizeError);
    }
    auto& basic = roms.n88.emplace();
    std::copy_n(data.begin(), basic.size(), basic.begin());
    for (unsigned i = 0; i < roms.expansion.size(); ++i) {
        auto& bank = roms.expansion[i].emplace();
        std::copy_n(data.begin() + 0x0C000 + i * bank.size(), bank.size(), bank.begin());
    }
    auto& disk = std::get<DiskSubsystem::FaRom>(roms.disk.emplace());
    std::copy_n(data.begin() + 0x14000, disk.size(), disk.begin());
    if (data.size() == p88srFullSize) {
        auto& n = roms.n.emplace();
        std::copy_n(data.begin() + 0x16000, 0x6000, n.begin());
        std::copy_n(data.begin() + 0x08000, 0x2000, n.begin() + 0x6000);
    }
}

} // namespace

std::vector<RomSource> findRomSources(const std::filesystem::path& directory,
                                      std::optional<MachineModel> preferredModel)
{
    std::vector<RomSource> sources;
    std::filesystem::path incomplete;
    Message missing = Message::MissingMainRom;
    for (const auto& path : {directory, directory / "FA", directory / "pbios", directory / "MA"}) {
        const bool hasMain = std::filesystem::exists(path / "n88.rom");
        const auto disk = findNamedRom(path, diskNames);
        const bool hasDisk = !disk.empty();
        if (hasMain != hasDisk) {
            const auto problem = hasMain ? Message::MissingDiskRom : Message::MissingMainRom;
            if (path == directory) {
                invalidFile(path, problem);
            }
            if (incomplete.empty()) {
                incomplete = path;
                missing = problem;
            }
            continue;
        }
        if (!hasMain) {
            const auto packed = path / "PC88.rom";
            if (path == directory && std::filesystem::exists(packed)) {
                sources.push_back({RomLayout::P88sr, packed});
            }
            continue;
        }
        const bool ma = path == directory / "MA";
        sources.push_back({ma ? RomLayout::Ma : RomLayout::Fa, path});
    }
    if (sources.empty() && !incomplete.empty()) {
        invalidFile(incomplete, missing);
    }
    if (preferredModel) {
        const auto preferredDirectory = directory / (*preferredModel == MachineModel::Ma ? "MA" : "FA");
        const auto preferredLayout = *preferredModel == MachineModel::Ma ? RomLayout::Ma : RomLayout::Fa;
        const auto preferred = std::ranges::find_if(sources, [&](const RomSource& source) {
            return source.path == preferredDirectory && source.layout == preferredLayout;
        });
        if (preferred != sources.end()) {
            return {*preferred};
        }
    }
    return sources;
}

RomImages loadRoms(const RomSource& source, std::string* diagnostics)
{
    const auto& path = source.path;
    const bool packed = source.layout == RomLayout::P88sr;
    const auto directory = packed ? path.parent_path() : path;
    RomImages roms;
    bool quasiFirst = false;
    if (packed) {
        loadP88sr(path, roms);
    } else {
        readFixed(path / "n88.rom", roms.n88.emplace());
        const auto disk = findNamedRom(path, diskNames);
        if (disk.empty()) {
            invalidFile(path, Message::MissingDiskRom);
        }
        quasiFirst = disk.filename() == diskNames[1];
        std::error_code error;
        const auto length = std::filesystem::file_size(disk, error);
        if (!error && length == DiskSubsystem::MaRom{}.size() && source.layout != RomLayout::Pbios) {
            readFixed(disk, roms.disk.emplace().emplace<DiskSubsystem::MaRom>());
        } else {
            readFixed(disk, std::get<DiskSubsystem::FaRom>(roms.disk.emplace()));
        }
        if (source.layout != RomLayout::Pbios) {
            if (!readOptionalRom(path, nBasicNames, quasiFirst, roms.n.emplace(), diagnostics)) {
                roms.n.reset();
            }
            for (unsigned i = 0; i < roms.expansion.size(); ++i) {
                auto& bank = roms.expansion[i];
                if (!readOptionalRom(path, expansionRoms[i], quasiFirst, bank.emplace(), diagnostics)) {
                    bank.reset();
                }
            }
        }
    }

    const auto loadShared = [&]<typename Image>(std::shared_ptr<const Image>& slot, RomNames names) {
        auto image = std::make_shared<Image>();
        if (readOptionalRom(directory, names, quasiFirst, *image, diagnostics)) {
            slot = std::move(image);
        }
    };
    if (!source.kanji1.empty()) {
        auto kanji = std::make_shared<RomImages::Kanji>();
        readFixed(source.kanji1, *kanji);
        roms.kanji1 = std::move(kanji);
    } else {
        loadShared(roms.kanji1, {"kanji1.rom", "n88knj1.rom"});
    }
    loadShared(roms.kanji2, {"kanji2.rom", "n88knj2.rom"});
    loadShared(roms.dictionary, {"jisyo.rom", "n88jisho.rom"});

    if (!source.font.empty()) {
        readFixed(source.font, roms.font.emplace());
    } else {
        if (source.kanji1.empty() &&
            !readOptionalRom(directory, {"font.rom", nullptr}, false, roms.font.emplace(), diagnostics)) {
            roms.font.reset();
        }
        if (!roms.font && roms.kanji1) {
            auto& font = roms.font.emplace();
            std::copy_n(roms.kanji1->begin() + 0x1000, font.size(), font.begin());
        }
    }
    return roms;
}

std::optional<RhythmRom> loadOptionalRhythmRom(const std::filesystem::path& directory,
                                              const std::filesystem::path& overridePath)
{
    if (!overridePath.empty()) {
        return loadRhythmRom(overridePath);
    }
    const auto path = directory / "rhythm.rom";
    if (std::filesystem::exists(path)) {
        return loadRhythmRom(path);
    }
    return std::nullopt;
}

void mountDiskFile(Machine& machine, unsigned drive, const std::filesystem::path& path,
                   unsigned imageNumber)
{
    std::array<std::filesystem::path, 2> paths;
    std::array<std::optional<unsigned>, 2> numbers;
    std::array<DiskFile, 2> disks;
    if (drive >= paths.size()) {
        invalidFile(path, Message::InvalidDrive);
    }
    paths[drive] = path;
    numbers[drive] = imageNumber;
    DiskFile::mountSet(machine, disks, DiskFile::loadSet(paths, numbers, false));
}

std::unique_ptr<Machine> restartMachine(const Machine& machine, MachineConfig config, const RomImages& roms,
                                        RomLayout layout)
{
    config.diskBoot = !machine.diskImage(0).empty();
    if (config.diskBoot && !roms.disk) {
        throw UiError(Message::DiskRomRequired);
    }
    if (!config.diskBoot && layout == RomLayout::Pbios) {
        throw UiError(Message::PbiosNeedsDisk);
    }
    auto fresh = std::make_unique<Machine>(config, roms);
    fresh->preserveExtendedRamFrom(machine);
    if (!fresh->mountD88({machine.diskImage(0), machine.diskImage(1)})) {
        throw std::logic_error("Cannot restore mounted disks on reset");
    }
    return fresh;
}

DiskFile DiskFile::load(const std::filesystem::path& path)
{
    const auto bytes = readBytes(path, D88Image::minimumHeaderSize, std::numeric_limits<std::uint32_t>::max());
    const auto entries = D88Image::members(bytes);
    if (!entries) {
        invalidFile(path, Message::InvalidD88);
    }
    DiskFile candidate;
    candidate.file_ = std::make_shared<File>();
    candidate.file_->path = path;
    for (const auto [offset, size] : *entries) {
        candidate.file_->members.emplace_back(bytes.begin() + offset, bytes.begin() + offset + size);
    }
    return candidate;
}

DiskFile DiskFile::create(const std::filesystem::path& path, bool highDensity)
{
    DiskFile disk;
    disk.file_ = std::make_shared<File>(File{path, {D88Image::blank(highDensity)}, false, true});
    disk.publish(path, false);
    disk.selected_ = 1;
    return disk;
}

bool DiskFile::sameFile(const std::filesystem::path& path) const
{
    std::error_code error;
    return configured() && (this->path() == path || std::filesystem::equivalent(this->path(), path, error));
}

std::array<DiskFile, 2> DiskFile::loadSet(const std::array<std::filesystem::path, 2>& paths,
    const std::array<std::optional<unsigned>, 2>& numbers, bool autoSecond)
{
    std::array<DiskFile, 2> candidates;
    auto& [first, second] = candidates;
    if (!paths[0].empty()) {
        first = load(paths[0]);
        first.selected_ = numbers[0].value_or(1);
        first.validateNumber(first.selected_);
    }
    if (!paths[1].empty()) {
        second = first.sameFile(paths[1]) ? first : load(paths[1]);
        second.selected_ = numbers[1].value_or(1);
    } else if (autoSecond && first.selected_ &&
               (numbers[1] || (first.count() >= 2 && first.selected_ != 2))) {
        second = first;
        second.selected_ = numbers[1].value_or(2);
    }
    if (second.configured()) {
        second.validateNumber(second.selected_);
    }
    return candidates;
}

void DiskFile::mountSet(Machine& machine, std::array<DiskFile, 2>& current, std::array<DiskFile, 2> candidates)
{
    for (auto& candidate : candidates) {
        if (candidate.configured()) {
            for (const auto& old : current) {
                if (old.sameFile(candidate.path())) {
                    candidate.file_ = old.file_;
                    break;
                }
            }
        }
    }
    const auto& first = candidates[0].configured() ? candidates[0] : current[0];
    const auto& second = candidates[1].configured() ? candidates[1] : current[1];
    if (first.selected_ && first.selected_ == second.selected_ && first.shares(second)) {
        invalidFile(first.path(), Message::DiskAlreadyMounted);
    }

    std::array<std::span<const std::uint8_t>, 2> images;
    for (unsigned i = 0; i < candidates.size(); ++i) {
        if (candidates[i].configured()) {
            current[i].capture(machine, i);
        }
    }
    for (unsigned i = 0; i < candidates.size(); ++i) {
        if (candidates[i].configured()) {
            candidates[i].validateNumber(candidates[i].selected_);
            images[i] = candidates[i].member(candidates[i].selected_);
        }
    }
    if (!machine.mountD88(images)) {
        throw UiError(Message::MountD88);
    }
    for (unsigned i = 0; i < current.size(); ++i) {
        if (candidates[i].configured()) {
            current[i] = std::move(candidates[i]);
        }
    }
}

std::span<const std::uint8_t> DiskFile::member(unsigned number) const
{
    return file_->members[number - 1];
}

void DiskFile::validateNumber(unsigned number) const
{
    if (number == 0 || number > count()) {
        invalidFile(path(), Message::SelectD88Error);
    }
}

void DiskFile::select(Machine& machine, unsigned drive, unsigned imageNumber, const DiskFile& other)
{
    validateNumber(imageNumber);
    if (imageNumber == selected_) {
        return;
    }
    if (imageNumber == other.selected_ && shares(other)) {
        invalidFile(path(), Message::DiskAlreadyMounted);
    }
    capture(machine, drive);
    if (!machine.mountD88(drive, member(imageNumber))) {
        invalidFile(path(), Message::MountD88File);
    }
    selected_ = imageNumber;
}

void DiskFile::deselect(Machine& machine, unsigned drive)
{
    if (!selected_) {
        return;
    }
    capture(machine, drive);
    if (!machine.ejectD88(drive)) {
        invalidFile(path(), Message::EjectD88Error);
    }
    selected_ = 0;
}

void DiskFile::eject(Machine& machine, unsigned drive)
{
    deselect(machine, drive);
    *this = {};
}

bool DiskFile::dirty(const Machine& machine, unsigned drive) const
{
    return configured() && (file_->changed ||
        (selected_ && !std::ranges::equal(machine.diskImage(drive), member(selected_))));
}

void DiskFile::capture(const Machine& machine, unsigned drive) const
{
    if (!selected_) {
        return;
    }
    const auto mounted = machine.diskImage(drive);
    auto& working = file_->members[selected_ - 1];
    if (!std::ranges::equal(mounted, working)) {
        working.assign(mounted.begin(), mounted.end());
        file_->changed = true;
    }
}

std::string DiskFile::name(unsigned imageNumber) const
{
    const auto bytes = member(imageNumber).first(D88Image::nameSize);
    return {bytes.begin(), std::ranges::find(bytes, 0)};
}

std::string DiskFile::name() const
{
    return selected_ ? name(selected_) : std::string{};
}

bool DiskFile::writeProtected() const
{
    return selected_ && writeProtected(selected_);
}

bool DiskFile::writeProtected(unsigned imageNumber) const
{
    return member(imageNumber)[D88Image::protectOffset] != 0;
}

void DiskFile::saveAs(const Machine& machine, unsigned drive, const std::filesystem::path& destination,
                      const DiskFile& other)
{
    if (!configured()) {
        invalidFile(destination, Message::NoD88Assigned);
    }
    capture(machine, drive);
    if (shares(other)) {
        other.capture(machine, 1 - drive);
    }
    publish(destination, false);
}

void DiskFile::save(const Machine& machine, unsigned drive, const DiskFile& other)
{
    if (!created()) {
        invalidFile(path(), Message::UseSaveAs);
    }
    capture(machine, drive);
    if (shares(other)) {
        other.capture(machine, 1 - drive);
    }
    publish(path(), true);
}

void DiskFile::publish(const std::filesystem::path& destination, bool replace)
{
    auto temporary = destination;
    temporary += ".ace88.tmp";
#ifdef _WIN32
    auto* output = _wfopen(temporary.c_str(), L"wbx");
#else
    auto* output = std::fopen(temporary.c_str(), "wbx");
#endif
    if (!output) {
        invalidFile(destination, Message::CreateTemporaryD88);
    }
    bool written = true;
    for (const auto& member : file_->members) {
        if (std::fwrite(member.data(), 1, member.size(), output) != member.size()) {
            written = false;
            break;
        }
    }
    const bool closed = std::fclose(output) == 0;
    std::error_code error;
    bool published = false;
    if (written && closed) {
#ifdef _WIN32
        published = MoveFileExW(temporary.c_str(), destination.c_str(), replace ? MOVEFILE_REPLACE_EXISTING : 0) != 0;
#else
        if (replace) {
            std::filesystem::rename(temporary, destination, error);
        } else {
            std::filesystem::create_hard_link(temporary, destination, error);
        }
        published = !error;
#endif
    }
#ifdef _WIN32
    if (!published) {
        std::filesystem::remove(temporary, error);
    }
#else
    std::filesystem::remove(temporary, error);
#endif
    if (!published) {
        invalidFile(destination, replace ? Message::SaveD88Error : Message::SaveD88AsError);
    }
    file_->changed = false;
}

} // namespace ace88::frontend
