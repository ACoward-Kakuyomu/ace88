#include "machine.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string_view>

namespace {

using namespace ace88;

void expect(bool condition, const char* message)
{
    if (!condition) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

struct Program {
    RomImages roms;
    std::size_t pos = 0;

    Program() { roms.n88.emplace(); }

    void bytes(std::initializer_list<std::uint8_t> data)
    {
        std::copy(data.begin(), data.end(), roms.n88->begin() + pos);
        pos += data.size();
    }

    void out(std::uint8_t port, std::uint8_t value) { bytes({0x3E, value, 0xD3, port}); }
    void reg(std::uint8_t port, std::uint8_t address, std::uint8_t value)
    {
        out(port, address);
        out(port + 1, value);
    }
    void sample(std::uint8_t port, std::uint8_t result)
    {
        bytes({0xDB, port, 0x32, result, 0x90});
    }
    void store(std::uint8_t result, std::uint8_t value) { bytes({0x3E, value, 0x32, result, 0x90}); }
    void halt()
    {
        const auto loop = static_cast<std::uint16_t>(pos);
        bytes({0x76, 0xC3, static_cast<std::uint8_t>(loop), static_cast<std::uint8_t>(loop >> 8)}); // HALT; JP back if an interrupt wakes the CPU
    }
};

bool audible(const std::vector<StereoSample>& pcm)
{
    return std::ranges::any_of(pcm, [](auto x) { return x.left != 0 || x.right != 0; });
}

void ssg(Program& p, std::uint8_t port, std::uint8_t period)
{
    p.reg(port, 0, period);
    p.reg(port, 7, 0x3E);
    p.reg(port, 8, 0x0D);
}

void fm(Program& p, std::uint8_t port, bool opna, bool upperBank = false)
{
    const auto bank = upperBank ? (port == 0xA8 ? 0xAC : 0x46) : port;
    if (upperBank) {
        p.reg(port, 0x29, 0x9F); // Enable FM channels 4-6.
    }
    p.reg(bank, 0xB0, 0x07); // Four carriers.
    if (opna) {
        p.reg(bank, 0xB4, 0x80); // Left only.
    }
    for (auto op : {0, 4, 8, 12}) {
        p.reg(bank, 0x30 + op, 0x01);
        p.reg(bank, 0x40 + op, 0x00);
        p.reg(bank, 0x50 + op, 0x1F);
    }
    p.reg(bank, 0xA4, 0x22);
    p.reg(bank, 0xA0, 0x69);
    p.reg(port, 0x28, upperBank ? 0xF4 : 0xF0);
}

void audio()
{
    Program ports;
    ports.out(0x44, 0xFF);
    ports.sample(0x45, 0);
    ports.sample(0x46, 1);
    ports.out(0xA8, 0xFF);
    ports.sample(0xA9, 2);
    ports.sample(0xAC, 3);
    ports.out(0xAA, 0);
    ports.sample(0xAA, 4);
    ports.halt();

    for (auto config : {SoundConfig::Opn, SoundConfig::Opna, SoundConfig::OpnOpna,
                        SoundConfig::OpnaOpna}) {
        const bool opna = config == SoundConfig::Opna || config == SoundConfig::OpnaOpna;
        const bool expansion = config == SoundConfig::OpnOpna || config == SoundConfig::OpnaOpna;
        auto machine = std::make_unique<Machine>(MachineConfig{.sound = config}, ports.roms);
        machine->runUntil(2048);
        expect(machine->peek(0x9000) == (opna ? 1 : 0) &&
               (machine->peek(0x9001) == 0xFF) == !opna &&
               machine->peek(0x9002) == (expansion ? 1 : 0xFF) &&
               (machine->peek(0x9003) == 0xFF) == !expansion &&
               machine->peek(0x9004) == 0xFF, "Only installed chips and banks respond");
        Program tone;
        fm(tone, 0x44, opna);
        if (expansion) {
            ssg(tone, 0xA8, 0x38);
        }
        tone.halt();
        auto synth = std::make_unique<Machine>(MachineConfig{.sound = config}, tone.roms);
        std::vector<StereoSample> pcm;
        synth->runUntil(15'000, &pcm);
        expect(Machine::audioSampleRate == 166'400 && pcm.size() == 312 && audible(pcm),
               "Each configuration generates PCM on the virtual sample clock");
        if (opna) {
            expect(std::ranges::any_of(pcm, [](auto x) { return x.left != x.right; }),
                   "OPNA FM panning is retained");
        }
    }

    Program ssgOnly;
    ssg(ssgOnly, 0xA8, 0x38);
    ssgOnly.halt();
    auto split = std::make_unique<Machine>(MachineConfig{.sound = SoundConfig::OpnaOpna}, ssgOnly.roms);
    auto continuous = std::make_unique<Machine>(MachineConfig{.sound = SoundConfig::OpnaOpna}, ssgOnly.roms);
    std::vector<StereoSample> a, b;
    continuous->runUntil(20'000, &a);
    split->setMuted(true);
    split->runUntil(10'001, &b);
    expect(!audible(b), "Mute suppresses PCM");
    split->setMuted(false);
    split->runUntil(10'007, &b);
    constexpr Machine::Tick sampleTick = 209 * Sound::ticksPerSample;
    split->runUntil(sampleTick - 1, &b);
    const auto cpuBeforeSample = split->cpuTStates();
    expect(b.size() == 208 && split->now() == sampleTick - 1,
           "Stopping just before a PCM deadline leaves the sample pending");
    split->runUntil(sampleTick, &b);
    split->runUntil(sampleTick, &b);
    expect(b.size() == 209 && split->now() == sampleTick &&
           split->cpuTStates() == cpuBeforeSample + 1,
           "A shared PCM and CPU deadline is handled once at the requested stop tick");
    split->runUntil(20'000, &b);
    expect(a.size() == b.size() && std::equal(a.begin() + 208, a.end(), b.begin() + 208) &&
           audible(a) && std::ranges::all_of(a, [](auto x) { return x.left == x.right; }),
           "Muted/partitioned execution preserves expansion SSG phase and centering");

    Program extendedFm;
    fm(extendedFm, 0xA8, true, true);
    extendedFm.halt();
    auto upper = std::make_unique<Machine>(MachineConfig{.sound = SoundConfig::OpnOpna}, extendedFm.roms);
    std::vector<StereoSample> upperPcm;
    upper->runUntil(15'000, &upperPcm);
    expect(audible(upperPcm) && std::ranges::all_of(upperPcm, [](auto x) { return x.right == 0; }),
           "Expansion OPNA can play FM channel 4 through its upper bank");

    Program ram;
    ram.reg(0x46, 0x00, 0x60); // External RAM write.
    ram.reg(0x46, 0x08, 0x5A);
    ram.reg(0xAC, 0x00, 0x60);
    ram.reg(0xAC, 0x08, 0xA5);
    for (auto port : {0x46, 0xAC}) {
        ram.reg(port, 0x00, 0x20); // External RAM read.
        ram.out(port, 0x08);
        ram.sample(port + 1, 0x10);
        ram.sample(port + 1, 0x10); // Two dummy reads.
        ram.sample(port + 1, port == 0x46 ? 0x11 : 0x12);
    }
    ram.halt();
    auto dual = std::make_unique<Machine>(MachineConfig{.sound = SoundConfig::OpnaOpna}, ram.roms);
    dual->runUntil(3000);
    expect(dual->peek(0x9011) == 0x5A && dual->peek(0x9012) == 0xA5, "OPNA sample RAM is independent");
}

void beep()
{
    Program program;
    program.bytes({0xDB, 0x00, 0x2F, 0xE6, 0xA0, 0xD3, 0x40, 0x18, 0xF7});
    // Copy two keyboard bits to the speaker port so the host can time each transition.
    for (const auto config : {MachineConfig{.mode = BasicMode::V1S},
                              MachineConfig{.mode = BasicMode::V1H}, MachineConfig{},
                              MachineConfig{.clock = CpuClock::MHz8}}) {
        Machine machine(config, program.roms);
        const auto capture = [&](unsigned milliseconds) {
            std::vector<StereoSample> pcm;
            machine.runUntil(machine.now() + Machine::ticksPerSecond * milliseconds / 1000, &pcm);
            return pcm;
        };
        expect(!audible(capture(1)), "BEEP and FBEEP start silent");
        machine.setKey(machine.now(), 0, 7, true);
        capture(1);
        const auto direct = capture(1);
        const auto high = direct.front();
        expect(high.left > 0 && high.left == high.right &&
               std::ranges::all_of(direct, [=](auto sample) { return sample == high; }),
               "FBEEP writes a steady centered level");
        machine.setKey(machine.now(), 0, 5, true);
        expect(std::ranges::all_of(capture(1), [=](auto sample) { return sample == high; }),
               "FBEEP high holds the output high even when the oscillator is enabled");
        machine.setKey(machine.now(), 0, 7, false);
        capture(1);
        const auto tone = capture(10);
        unsigned edges = 0;
        for (std::size_t i = 1; i < tone.size(); ++i) {
            edges += tone[i - 1] != tone[i];
        }
        expect(edges >= 47 && edges <= 48 &&
               std::ranges::all_of(tone, [=](auto sample) {
                   return sample == high || sample == StereoSample{};
               }), "BEEP produces a centered 2400 Hz square wave in all tested modes and clock settings");
        machine.setKey(machine.now(), 0, 5, false);
        capture(1);
        expect(!audible(capture(1)), "Clearing both speaker bits silences the output");
    }

    Program mix;
    fm(mix, 0x44, true);
    for (auto op : {0, 4, 8, 12}) {
        mix.reg(0x44, 0x40 + op, 0x18);
    }
    mix.out(0x40, 0x80);
    mix.halt();
    Machine stereo({}, mix.roms);
    std::vector<StereoSample> pcm;
    stereo.runUntil(15'000, &pcm);
    expect(std::ranges::any_of(pcm, [](auto sample) {
               return sample.right > 0 && sample.left != sample.right;
           }), "FBEEP mixes into both channels alongside panned OPNA FM");
}

void audioInput()
{
    Program program;
    fm(program, 0x44, true);
    for (auto op : {0, 4, 8, 12}) {
        program.reg(0x44, 0x40 + op, 0x18); // Leave room to mix the effect without clipping.
    }
    program.reg(0x44, 0x02, 0x7E); // SSG channel B tone.
    program.reg(0x44, 0x07, 0x3D);
    program.bytes({0xDB, 0x05, 0xE6, 0x04, 0x20, 0xFA}); // Wait for Z.
    program.reg(0x44, 0x09, 0x0C);
    program.bytes({0xDB, 0x05, 0xE6, 0x04, 0x28, 0xFA}); // Wait for release.
    program.reg(0x44, 0x09, 0x00);
    program.halt();

    Machine withInput({}, program.roms);
    Machine withoutInput({}, program.roms);
    std::vector<StereoSample> played, bgm;
    withInput.runUntil(20'000, &played);
    const auto pressedAt = played.size();
    expect(withInput.setKey(withInput.now(), 5, 2, true), "Press the Z key on the guest matrix");
    withInput.runUntil(50'000, &played);
    const auto releasedAt = played.size();
    expect(withInput.setKey(withInput.now(), 5, 2, false), "Release the Z key");
    withInput.runUntil(52'000, &played);
    const auto effectOff = played.size();
    withInput.runUntil(65'000, &played);
    withoutInput.runUntil(65'000, &bgm);

    expect(played.size() == bgm.size() && audible(bgm), "FM plays in both runs");
    expect(std::ranges::equal(std::span(played).first(pressedAt), std::span(bgm).first(pressedAt)),
           "The keyboard-controlled SSG is silent before the press");
    expect(std::ranges::any_of(std::span(played).subspan(pressedAt, releasedAt - pressedAt),
                              [](auto x) { return x.right != 0; }),
           "The key press adds a centered SSG effect");
    expect(std::ranges::equal(std::span(played).subspan(effectOff), std::span(bgm).subspan(effectOff)),
           "Releasing the key leaves the FM playing alone");
    expect(std::ranges::equal(played, bgm, [](auto mix, auto fm) {
               return fm.right == 0 && int(mix.left) - mix.right == fm.left;
           }), "Mixing the SSG effect preserves the FM waveform and its left pan");
}

void writeReg(Sound& sound, Sound::Tick tick, std::uint8_t port, std::uint8_t reg, std::uint8_t data)
{
    sound.write(tick, port, reg);
    sound.write(tick, port + 1, data);
}

void advance(Sound& sound, Sound::Tick until)
{
    while (sound.nextEvent() <= until) {
        StereoSample ignored{};
        sound.step(sound.nextEvent(), ignored);
    }
}

void timers()
{
    for (auto config : {SoundConfig::Opn, SoundConfig::Opna}) {
        Sound sound(config, nullptr);
        writeReg(sound, 0, 0x44, 0x24, 0xFF);
        writeReg(sound, 0, 0x44, 0x25, 3);
        writeReg(sound, 0, 0x44, 0x26, 0xFF);
        writeReg(sound, 0, 0x44, 0x27, 0x0F);
        advance(sound, 143);
        expect((sound.read(143, 0x44) & 0x83) == 0x80, "BUSY before either timer expires");
        advance(sound, 144);
        expect((sound.read(144, 0x44) & 3) == 1 && !sound.interruptPending(),
               "Timer A expiry uses board time even while IRQ is masked");
        const auto busyEnd = config == SoundConfig::Opn ? 384 : 192;
        advance(sound, busyEnd - 1);
        expect(sound.read(busyEnd - 1, 0x44) & 0x80, "BUSY holds until its deadline");
        advance(sound, busyEnd);
        expect(!(sound.read(busyEnd, 0x44) & 0x80), "BUSY clears on its deadline");
        sound.write(busyEnd, 0x32, 0);
        expect(sound.interruptPending(), "Unmask presents a held chip IRQ");
        sound.acknowledge();
        expect(!sound.interruptPending() && (sound.read(busyEnd, 0x44) & 1),
               "Acknowledging a board IRQ leaves the chip flag set");
        writeReg(sound, busyEnd, 0x44, 0x27, 0x1E);
        advance(sound, 2303);
        expect((sound.read(2303, 0x44) & 3) == 0 && !sound.interruptPending(),
               "Timer A stopped and cleared; Timer B has not expired");
        advance(sound, 2304);
        expect((sound.read(2304, 0x44) & 3) == 2 && sound.interruptPending(),
               "Timer B status and IRQ at its deadline");
        sound.acknowledge();
        writeReg(sound, 2304, 0x44, 0x27, 0x2D);
        advance(sound, 2448);
        expect((sound.read(2448, 0x44) & 3) == 1 && sound.interruptPending(),
               "Timer A restarts after clearing Timer B");
    }

    Sound sound(SoundConfig::OpnaOpna, nullptr);
    sound.write(0, 0x32, 0);
    sound.write(0, 0xAA, 0);
    for (const auto port : {0x44, 0xA8}) {
        writeReg(sound, 0, port, 0x24, 0xFF);
        writeReg(sound, 0, port, 0x25, 3);
    }
    writeReg(sound, 1, 0x44, 0x27, 0x05);
    writeReg(sound, 2, 0xA8, 0x27, 0x05);
    advance(sound, 144);
    expect(sound.nextEvent() == 145, "The earlier timer precedes the next PCM sample");
    writeReg(sound, 144, 0x44, 0x27, 0x10);
    expect(sound.nextEvent() == 146 && !sound.interruptPending(),
           "Stopping the earlier timer immediately exposes the expansion timer deadline");
    StereoSample ignored{};
    expect(!sound.step(146, ignored) && sound.nextEvent() == 192 && sound.interruptPending(),
           "A timer-only event raises IRQ and advances the deadline without generating PCM");
    expect((sound.read(146, 0xA8) & 3) == 1 && (sound.read(146, 0x44) & 3) == 0,
           "Only the expansion timer expires");

    sound.acknowledge();
    writeReg(sound, 146, 0xA8, 0x27, 0x10);
    writeReg(sound, 147, 0x44, 0x27, 0x05);
    advance(sound, 288);
    expect(sound.nextEvent() == 291 && !sound.interruptPending(),
           "The restarted main timer supersedes the canceled expansion timer");
    expect(!sound.step(291, ignored) && sound.nextEvent() == 336 && sound.interruptPending() &&
           (sound.read(291, 0x44) & 3) == 1 && (sound.read(291, 0xA8) & 3) == 0,
           "The restarted timer fires on the main chip between PCM samples");

    Sound simultaneous(SoundConfig::OpnaOpna, nullptr);
    simultaneous.write(0, 0x32, 0);
    simultaneous.write(0, 0xAA, 0);
    for (const auto port : {0x44, 0xA8}) {
        writeReg(simultaneous, 0, port, 0x24, 0xFF);
        writeReg(simultaneous, 0, port, 0x25, 3);
        writeReg(simultaneous, 0, port, 0x27, 0x05);
    }
    advance(simultaneous, 144);
    expect(simultaneous.interruptPending(), "Simultaneous timer expiry raises the board IRQ");
    simultaneous.write(144, 0xAA, 0x80);
    expect(simultaneous.interruptPending(), "Masking an active chip leaves the latched board IRQ pending");
    simultaneous.acknowledge();
    expect(!simultaneous.interruptPending() &&
           (simultaneous.read(144, 0x44) & 3) == 1 && (simultaneous.read(144, 0xA8) & 3) == 1,
           "One acknowledgement clears the shared IRQ and preserves both timer flags");
    simultaneous.write(144, 0xAA, 0);
    expect(simultaneous.interruptPending(), "Unmasking the expansion chip presents a new board IRQ");
}

void interrupts()
{
    Program p;
    p.bytes({0xF3, 0x31, 0, 0xBF, 0x3E, 0x20, 0xED, 0x47, 0xED, 0x5E});
    for (auto port : {0x44, 0xA8}) {
        p.reg(port, 0x24, 0xFF);
        p.reg(port, 0x25, 3);
        p.reg(port, 0x27, 5);
    }
    p.out(0xE4, 4);
    p.out(0x32, 0); // Main IRQ pending but excluded by E4h.
    p.bytes({0xFB, 0x06, 0, 0x10, 0xFE, 0xF3}); // EI; LD B,0; DJNZ loop; DI.
    p.out(0xE6, 3);
    p.bytes({0xDB, 0x40, 0xE6, 0x20, 0x28, 0xFA}); // Wait for the VRTC rising edge.
    p.out(0xE4, 5);
    p.bytes({0xFB}); // EI; VRTC, 600 Hz, then sound.
    p.bytes({0x3A, 0x02, 0x90, 0xFE, 1, 0x20, 0xF9}); // Wait for first sound IRQ.
    p.out(0xE6, 0);
    p.out(0xAA, 0); // The expansion chip is still asserting its own IRQ.
    p.sample(0x44, 3);
    p.sample(0xA8, 4);
    p.halt();

    p.pos = 0x2002;
    p.bytes({0, 3, 0x20, 3, 0, 0, 0x40, 3});
    p.pos = 0x300;
    p.store(0, 2);
    p.out(0xE4, 5);
    p.bytes({0xFB, 0xED, 0x4D});
    p.pos = 0x320;
    p.bytes({0x3A, 0, 0x90, 0x32, 1, 0x90});
    p.out(0xE4, 5);
    p.bytes({0xFB, 0xED, 0x4D});
    p.pos = 0x340;
    p.bytes({0x3A, 1, 0x90, 0x32, 5, 0x90, 0x21, 2, 0x90, 0x34});
    p.out(0xE4, 5);
    p.bytes({0xFB, 0xED, 0x4D});

    for (auto clock : {CpuClock::MHz4, CpuClock::MHz8}) {
        Machine machine({.clock = clock, .sound = SoundConfig::OpnOpna}, p.roms);
        machine.setMuted(true);
        machine.runUntil(100'000);
        expect(machine.peek(0x9002) == 0, "Sound IRQ excluded at threshold four");
        machine.runUntil(145'000);
        expect(machine.peek(0x9005) == 2 && machine.peek(0x9002) == 2 &&
               machine.peek(0x9003) == 1 && machine.peek(0x9004) == 1,
               "VRTC and 600 Hz precede IM2 vector 08h, and both sound sources latch independently");
    }
}

std::vector<std::uint8_t> wave(bool stereo = false)
{
    std::vector<std::uint8_t> bytes;
    const auto letters = [&](std::string_view text) { bytes.insert(bytes.end(), text.begin(), text.end()); };
    const auto le = [&](unsigned value, unsigned count) {
        for (unsigned i = 0; i < count; ++i) {
            bytes.push_back(static_cast<std::uint8_t>(value >> (i * 8)));
        }
    };
    const unsigned channels = stereo ? 2 : 1;
    const unsigned dataSize = 1600 * 2 * channels;
    letters("RIFF");
    le(36 + dataSize + 10, 4);
    letters("WAVEJUNK"); // Unknown odd-length chunk and its padding.
    le(1, 4);
    le(0xA5, 1);
    le(0, 1);
    letters("fmt ");
    le(16, 4);
    le(1, 2);
    le(channels, 2);
    le(44'100, 4);
    le(88'200 * channels, 4);
    le(2 * channels, 2);
    le(16, 2);
    letters("data");
    le(dataSize, 4);
    for (unsigned i = 0; i < 1600; ++i) {
        const int sample = i < 160 ? 512 : (i / 40 % 2 ? 12000 : -12000);
        le(stereo ? sample + 100 : sample, 2);
        if (stereo) {
            le(sample - 100, 2);
        }
    }
    return bytes;
}

void playRhythm(const RhythmRom& image)
{
    constexpr std::array slotBytes{448, 640, 5952, 384, 640, 128};
    for (std::uint8_t part = 0; part < slotBytes.size(); ++part) {
        Program p;
        const bool expansion = part % 2 != 0;
        const auto port = expansion ? 0xA8 : 0x44;
        p.reg(port, 0x11, 0x3F);
        p.reg(port, 0x18 + part, 0x9F); // Maximum level, left only.
        p.reg(port, 0x10, 1u << part);
        p.halt();
        Machine silent({.sound = SoundConfig::OpnaOpna}, p.roms);
        p.roms.rhythm = image;
        Machine loaded({.sound = SoundConfig::OpnaOpna}, p.roms);
        std::vector<StereoSample> silence, pcm;
        silent.runUntil(8'000, &silence);
        loaded.runUntil(8'000, &pcm);
        expect(silence.size() == pcm.size() && !audible(silence) && audible(pcm) &&
               std::ranges::all_of(pcm, [](auto x) { return x.right == 0; }),
               "Every rhythm slot plays on its selected chip and is silent without a ROM");
        pcm.clear();
        const auto duration = slotBytes[part] * 2 * (part < 4 ? 432 : 864);
        loaded.runUntil(duration + 20'000, &pcm);
        expect(!audible(std::vector<StereoSample>(pcm.end() - 200, pcm.end())),
               "Rhythm stops after the last slot byte");
    }
}

void rhythm()
{
    const auto input = wave();
    RhythmWaves waves;
    waves.fill(input);
    const auto image = encodeRhythmRom(waves);
    expect(image == encodeRhythmRom(waves), "Wave conversion is repeatable");
    for (auto start : {0x0000, 0x01C0, 0x0440, 0x1B80, 0x1D00, 0x1F80}) {
        expect(image[start] == 0x70, "Each ADPCM-A slot resets prediction and writes the high nibble first");
    }
    const auto stereo = wave(true);
    waves.fill(stereo);
    expect(image == encodeRhythmRom(waves), "Stereo channels downmix to the same samples as mono");
    waves.fill(input);
    auto invalid = input;
    invalid[30] = 3; // IEEE float in a PCM fixture.
    for (auto bad : {std::span<const std::uint8_t>(input).first(input.size()-1),
                     std::span<const std::uint8_t>(invalid)}) {
        waves[5] = bad;
        bool rejected = false;
        try {
            static_cast<void>(encodeRhythmRom(waves));
        } catch (const std::runtime_error&) {
            rejected = true;
        }
        expect(rejected, "Invalid WAV must be rejected");
    }
    playRhythm(image);
}

} // namespace

int main(int argc, char* argv[])
{
    const std::string_view suite = argc > 1 ? argv[1] : "";
    if (suite == "audio") {
        audio();
    } else if (suite == "beep") {
        beep();
    } else if (suite == "audio-input") {
        audioInput();
    } else if (suite == "timers") {
        timers();
    } else if (suite == "interrupts") {
        interrupts();
    } else if (suite == "rhythm") {
        rhythm();
    } else if (suite == "rhythm-file" && argc == 3) {
        try {
            playRhythm(ace88::loadRhythmRom(argv[2]));
        } catch (const std::runtime_error& error) {
            std::cerr << error.what() << '\n';
            return 1;
        }
    } else {
        return 2;
    }
}
