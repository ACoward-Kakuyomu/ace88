#pragma once

#include "machine.h"

#include <filesystem>
#include <memory>
#include <string>

namespace ace88::frontend {

enum class RomLayout { Fa, Pbios, P88sr, Ma };

struct RomSource {
    RomLayout layout;
    std::filesystem::path path;
    std::filesystem::path font;
    std::filesystem::path kanji1;
};

RomImages loadRoms(const RomSource& source, std::string* diagnostics = nullptr);
std::vector<RomSource> findRomSources(const std::filesystem::path& directory,
                                      std::optional<MachineModel> preferredModel = std::nullopt);
std::optional<RhythmRom> loadOptionalRhythmRom(const std::filesystem::path& directory,
                                              const std::filesystem::path& overridePath);
// Validates the D88 and mounts it through the machine's usual media interface.
void mountDiskFile(Machine& machine, unsigned drive, const std::filesystem::path& path,
                   unsigned imageNumber = 1);
std::unique_ptr<Machine> restartMachine(const Machine& machine, MachineConfig config, const RomImages& roms,
                                        RomLayout layout);

class DiskFile {
public:
    static std::array<DiskFile, 2> loadSet(const std::array<std::filesystem::path, 2>& paths,
        const std::array<std::optional<unsigned>, 2>& numbers = {}, bool autoSecond = true);
    static void mountSet(Machine& machine, std::array<DiskFile, 2>& current, std::array<DiskFile, 2> candidates);
    static DiskFile create(const std::filesystem::path& path, bool highDensity = false);
    void select(Machine& machine, unsigned drive, unsigned imageNumber, const DiskFile& other);
    void deselect(Machine& machine, unsigned drive);
    void eject(Machine& machine, unsigned drive);
    void saveAs(const Machine& machine, unsigned drive, const std::filesystem::path& destination,
                const DiskFile& other);
    void save(const Machine& machine, unsigned drive, const DiskFile& other);
    bool dirty(const Machine& machine, unsigned drive) const;
    bool configured() const { return bool(file_); }
    bool created() const { return file_ && file_->created; }
    bool shares(const DiskFile& other) const { return file_ && file_ == other.file_; }
    bool sameFile(const std::filesystem::path& path) const;
    unsigned selected() const { return selected_; }
    std::size_t count() const { return file_ ? file_->members.size() : 0; }
    const std::filesystem::path& path() const
    {
        static const std::filesystem::path empty;
        return file_ ? file_->path : empty;
    }
    std::string name(unsigned imageNumber) const;
    std::string name() const;
    bool writeProtected(unsigned imageNumber) const;
    bool writeProtected() const;

private:
    static DiskFile load(const std::filesystem::path& path);
    void validateNumber(unsigned number) const;
    std::span<const std::uint8_t> member(unsigned number) const;
    void capture(const Machine& machine, unsigned drive) const;
    void publish(const std::filesystem::path& destination, bool replace);

    struct File {
        std::filesystem::path path;
        std::vector<std::vector<std::uint8_t>> members;
        bool changed = false;
        bool created = false;
    };
    std::shared_ptr<File> file_;
    unsigned selected_ = 0;
};

} // namespace ace88::frontend
