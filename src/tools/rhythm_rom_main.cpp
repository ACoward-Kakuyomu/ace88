#include "rhythm_rom.h"

#include <fstream>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

std::vector<std::uint8_t> readWave(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const std::streamoff size = file.tellg();
    if (size < 12 || size > 0xFFFF'FFFFLL + 8) {
        throw std::runtime_error("unreadable WAV or invalid RIFF file size");
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    if (!file.seekg(0).read(reinterpret_cast<char*>(bytes.data()), size)) {
        throw std::runtime_error("could not read WAV");
    }
    return bytes;
}

} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t* argv[])
#else
int main(int argc, char* argv[])
#endif
{
    if (argc != 8) {
        std::cerr << "Usage: ace88-rhythm-rom OUT.rom BD.wav SD.wav TOP.wav HH.wav TOM.wav RIM.wav\n";
        return 2;
    }

    try {
        const std::filesystem::path output(argv[1]);
        if (std::filesystem::exists(output)) {
            throw std::runtime_error("output file already exists");
        }
        ace88::RhythmWaves waves;
        std::array<std::vector<std::uint8_t>, waves.size()> input;
        for (std::size_t i = 0; i < waves.size(); ++i) {
            try {
                input[i] = readWave(argv[i + 2]);
            } catch (const std::runtime_error& error) {
                throw std::runtime_error("WAV " + std::to_string(i + 1) + ": " + error.what());
            }
            waves[i] = input[i];
        }
        const auto rom = ace88::encodeRhythmRom(waves);
        std::ofstream file(output, std::ios::binary);
        file.write(reinterpret_cast<const char*>(rom.data()), rom.size());
        file.close();
        if (!file) {
            throw std::runtime_error("could not write rhythm ROM");
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
