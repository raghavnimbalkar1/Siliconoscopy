#include "ui/hardware.hpp"
#include "ui/keymap.hpp"
#include "collectors/inputs.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <numbers>

namespace siliconoscopy::ui {
namespace {
using namespace std::chrono_literals;
constexpr std::array names{"Display", "Keyboard", "Left", "Right", "Stereo"};
constexpr std::array prompts{"[P] Solid colors", "[K] Keyboard", "[L] Left speaker",
                             "[R] Right speaker", "[T] Stereo"};
constexpr std::array shortcuts{ImGuiKey_P, ImGuiKey_K, ImGuiKey_L, ImGuiKey_R, ImGuiKey_T};
constexpr std::array<ImU32, 6> colors{
    IM_COL32(255,0,0,255), IM_COL32(0,255,0,255), IM_COL32(0,0,255,255),
    IM_COL32(255,255,255,255), IM_COL32(0,0,0,255), IM_COL32(128,128,128,255)
};
constexpr int rate = 48000;

std::string play(Tone channel, const std::string& output) {
    SDL_AudioSpec want{}, obtained{};
    want.freq = rate;
    want.channels = 2;
    want.format = AUDIO_S16SYS;
    // A short precomputed tone can tolerate more buffering. This gives the
    // ALSA worker time to run even under software rendering and emulation.
    want.samples = 4096;
    const auto device = SDL_OpenAudioDevice(output.empty() ? nullptr : output.c_str(), 0, &want, &obtained, 0);
    if (!device) return SDL_GetError();
    struct Close {
        SDL_AudioDeviceID id;
        ~Close() { SDL_CloseAudioDevice(id); }
    } close{device};
    if (obtained.channels != 2 || obtained.format != want.format || obtained.freq != rate)
        return "Stereo output unavailable";
    const auto pcm = samples(channel);
    if (SDL_QueueAudio(device, pcm.data(), Uint32(pcm.size()*sizeof(short)))) return SDL_GetError();
    SDL_PauseAudioDevice(device, 0);
    const auto deadline = Clock::now() + 3s;
    while (SDL_GetQueuedAudioSize(device)) {
        if (SDL_GetAudioDeviceStatus(device) != SDL_AUDIO_PLAYING || Clock::now() >= deadline)
            return "Playback interrupted";
        SDL_Delay(10);
    }
    // Queue depletion means SDL has submitted the last chunk to the backend.
    // Allow the last two periods to drain before closing the device.
    SDL_Delay(20 + 2000 * obtained.samples / obtained.freq);
    return "Played";
}

std::string keyName(int code) {
    const char* name = SDL_GetScancodeName(static_cast<SDL_Scancode>(code));
    if (name && *name) return name;
    return "#" + std::to_string(code);
}
} // namespace

std::vector<short> samples(Tone tone) {
    constexpr int length = rate * 3 / 4;
    std::vector<short> data(length * 2);
    for (int i = 0; i < length; ++i) {
        const auto fade = std::min({1.0, i / 960.0, (length-1-i) / 960.0});
        const auto wave = std::sin(2*std::numbers::pi*440*i/rate);
        auto value = static_cast<short>(std::lround(3000 * fade * wave));
        data[2*i] = tone == Tone::right ? 0 : value;
        data[2*i+1] = tone == Tone::left ? 0 : value;
    }
    return data;
}

void Keys::process(const SDL_Event& event) {
    if (event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_FOCUS_LOST) held.reset();
    if (event.type != SDL_KEYUP && event.type != SDL_KEYDOWN) return;
    const auto key = event.key.keysym.scancode;
    if (key <= SDL_SCANCODE_UNKNOWN || key >= SDL_NUM_SCANCODES) return;
    held[key] = event.type == SDL_KEYDOWN;
    if (held[key]) {
        seen.set(key);
        last = key;
        rollover = std::max(rollover, held.count());
    }
}

void Hardware::back() {
    if (restoreWindow_) SDL_SetWindowFullscreen(window_, 0);
    restoreWindow_ = false;
    if (screen_ == Screen::keyboard)
        std::cout << "SILICON: keyboard seen=" << keys_.seen.count() << " rollover=" << keys_.rollover << std::endl;
    keys_.held.reset();
    screen_ = Screen::menu;
}

bool Hardware::event(const SDL_Event& event) {
    if (screen_ == Screen::menu) return false;
    const bool key = event.type == SDL_KEYDOWN && !event.key.repeat;
    if (screen_ == Screen::keyboard) {
        keys_.process(event);
        if (event.type == SDL_KEYUP && event.key.keysym.scancode == SDL_SCANCODE_ESCAPE) back();
        return event.type == SDL_KEYDOWN;
    }
    if (key && event.key.keysym.scancode == SDL_SCANCODE_ESCAPE) {
        back();
        return true;
    }
    if (key || event.type == SDL_MOUSEBUTTONDOWN) {
        if (++pixel_ == int(colors.size())) back();
    }
    // Key releases still reach ImGui so the key used to enter cannot stick.
    return event.type == SDL_KEYDOWN || event.type == SDL_MOUSEBUTTONDOWN;
}

bool Hardware::capture(const Console& c) {
    if (screen_ == Screen::menu) return false;
    if (screen_ == Screen::pixels) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_None);
        c.fill({0, 0, c.width, c.height}, colors[pixel_]);
        colors_.set(pixel_);
    } else matrix(c);
    return true;
}

void Hardware::matrix(const Console& c) {
    c.fill({0, 0, c.width, c.height}, color::screen);
    c.fill({0, 0, c.width, 2*c.line}, color::bar);
    c.print(c.margin, c.line/2, "KEYBOARD   /   Held keys", color::text);
    const Rect exit{c.width-c.margin-13*c.cell, 0, 13*c.cell, 2*c.line};
    c.center(exit, "[Esc] Return", color::cyan);
    if (exit.clicked()) back();
    std::bitset<SDL_NUM_SCANCODES> extra = keys_.seen;
    const float w = (c.width-2*c.margin)/17;
    const float h = std::min(2.5f*c.line, (c.height-10*c.line)/7);
    for (int r = 0; r < 7; ++r) {
        float x = c.margin;
        for (const auto& cap : keyboardRows[r]) {
            const auto code = cap.code;
            if (!code) break;
            extra.reset(code);
            Rect key{x, 3*c.line+r*h, w*cap.cells-3, h-3};
            x += w*cap.cells;
            const bool down = keys_.held[code];
            c.fill(key, down ? color::cyan : keys_.seen[code] ? color::selected : color::strip);
            auto label = cap.label ? std::string(cap.label) : keyName(code);
            if (label.starts_with("Keypad ")) label = label.substr(7);
            c.center(key, label, down ? color::screen : color::text);
        }
    }
    float y = 3.5f*c.line + h*7;
    c.print(c.margin, y, "Seen  "+std::to_string(keys_.seen.count())+"    Held  "+std::to_string(keys_.held.count())+
            "    Most at once  "+std::to_string(keys_.rollover), color::cyan);
    std::string held;
    for (int i = 1; i < SDL_NUM_SCANCODES; ++i) if (keys_.held[i]) held += keyName(i)+"  ";
    c.print(c.margin, y+1.6f*c.line, held.empty() ? "Press any combination" : held, color::text, c.width-2*c.margin);
    if (extra.any()) {
        std::string extended = "Also seen  ";
        for (int i = 1; i < SDL_NUM_SCANCODES; ++i) if (extra[i]) extended += keyName(i)+"  ";
        c.print(c.margin, y+4.4f*c.line, extended, color::secondary, c.width-2*c.margin);
    }
    if (keys_.last != SDL_SCANCODE_UNKNOWN)
        c.print(c.margin, y+3*c.line, "Last  "+keyName(keys_.last)+"   /   SDL "+std::to_string(keys_.last), color::secondary);
}

void Hardware::start(int row) {
    message_.clear();
    observations_[row].clear();
    if (row == 0) {
        if (window_ && !(SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN)) {
            if (SDL_SetWindowFullscreen(window_, SDL_WINDOW_FULLSCREEN_DESKTOP)) {
                message_ = SDL_GetError();
                return;
            }
            restoreWindow_ = true;
        }
        pixel_ = 0;
        colors_.reset();
        screen_ = Screen::pixels;
    } else if (row == 1) {
        keys_ = {};
        screen_ = Screen::keyboard;
    } else {
        playing_ = row-2;
        devices_[playing_] = outputs_[output_];
        played_[playing_] = "Playing...";
        audio_ = std::async(std::launch::async, play, static_cast<Tone>(playing_),
                            output_ ? outputs_[output_] : std::string{});
    }
}

void Hardware::update() {
    if (busy() && audio_.wait_for(0s) == std::future_status::ready) {
        auto& result = played_[playing_];
        result = audio_.get();
        std::cout << "SILICON: audio " << names[playing_+2] << " " << result << std::endl;
        if (result != "Played") message_ = result;
        playing_ = -1;
    }
}

void Hardware::draw(const Console& c, Rect box, TestInput input, bool blocked) {
    if (!scanned_) {
        scanned_ = true;
        if (SDL_InitSubSystem(SDL_INIT_AUDIO)) message_ = SDL_GetError();
        else for (int i = 0; i < SDL_GetNumAudioDevices(0); ++i) {
            if (auto name = SDL_GetAudioDeviceName(i, 0)) outputs_.emplace_back(name);
        }
    }
    row_ = (row_+input.move+5)%5;
    float x = box.x+2*c.cell;
    float y = box.y+c.line;
    const float width = box.w-4*c.cell;
    auto title = [&](float at, std::string_view label) { c.print(x+width*at, y, label, color::cyan); };
    title(0, "TEST"); title(.42f, "ACTIVITY"); title(.73f, "OBSERVED");
    bool fire = input.activate;
    for (int i = 0; i < 5; ++i) {
        Rect row{x, y+(1.4f+1.65f*i)*c.line, width, 1.5f*c.line};
        if ((!input.locked && row.clicked()) || input.pressed(shortcuts[i])) { row_ = i; fire = true; }
        if (row_ == i) c.fill(row, color::selected);
        c.print(x+c.cell, row.y+.25f*c.line, prompts[i], color::text);
        auto status = i == 0 ? std::to_string(colors_.count())+"/6 colors" :
                      i == 1 ? std::to_string(keys_.seen.count())+" keys" : played_[i-2];
        c.print(x+.42f*width, row.y+.25f*c.line, status.empty() ? "Not played" : status, color::secondary, .29f*width);
        c.print(x+.73f*width, row.y+.25f*c.line, observations_[i].empty() ? "Unmarked" : observations_[i],
                observations_[i] == "Fail" ? color::alarm : color::text);
    }
    if (fire && !busy() && !blocked) start(row_);
    y += 10*c.line;
    c.rule(x, y, width, color::border);
    Rect output{x, y+c.line*.4f, width, 1.5f*c.line};
    if (!input.locked && !busy() && (output.clicked() || input.pressed(ImGuiKey_O))) output_ = (output_+1)%outputs_.size();
    c.print(x, output.y, "[O] Output   "+outputs_[output_], color::text, width);
    y += 2.2f*c.line;
    for (int i = 0; i < 3; ++i) {
        Rect option{x+i*18*c.cell, y, 17*c.cell, 1.5f*c.line};
        if (!input.locked && !busy() && (option.clicked() || input.pressed(std::array{ImGuiKey_Y,ImGuiKey_N,ImGuiKey_U}[i])))
            observations_[row_] = std::array{"Pass", "Fail", ""}[i];
        c.outline(option, color::border);
        c.center(option, std::array{"[Y] Pass", "[N] Fail", "[U] Clear"}[i], color::cyan);
    }
    std::string_view hint = row_ == 0 ? "Key or click advances colors. Esc returns." :
                            row_ == 1 ? "Hold several keys at once. Esc returns." :
                            "Listen at low volume. Mark what you heard.";
    if (blocked) hint = "Finish the current operation before starting a hardware check.";
    else if (!message_.empty()) hint = message_;
    c.print(x, y+2.2f*c.line, hint, color::secondary, width);
}

Metrics Hardware::report() const {
    Metrics fields;
    inputs::addNumber(fields, "Colors displayed", "SDL display", colors_.count(), "");
    inputs::addNumber(fields, "Unique keys", "SDL scancodes", keys_.seen.count(), "");
    inputs::addNumber(fields, "Maximum simultaneous keys", "SDL scancodes", keys_.rollover, "");
    for (int i = 0; i < 5; ++i) {
        if (i >= 2) inputs::addText(fields, std::string(names[i])+" playback",
                                   devices_[i-2].empty() ? "SDL audio" : devices_[i-2], played_[i-2], "Not played",
                                   !played_[i-2].empty() && played_[i-2] != "Played" && playing_ != i-2);
        inputs::addText(fields, std::string(names[i])+" observation", "Operator", observations_[i],
                        "Unmarked", observations_[i] == "Fail");
    }
    return fields;
}
} // namespace siliconoscopy::ui
