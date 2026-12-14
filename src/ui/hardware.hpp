#pragma once

#include "ui/console.hpp"
#include <SDL.h>
#include <array>
#include <bitset>
#include <future>
#include <vector>

namespace siliconoscopy::ui {
enum class Tone { left, right, stereo };
std::vector<short> samples(Tone tone);

struct Keys {
    std::bitset<SDL_NUM_SCANCODES> held, seen;
    SDL_Scancode last = SDL_SCANCODE_UNKNOWN;
    size_t rollover = 0;
    void process(const SDL_Event& event);
};

class Hardware {
public:
    void setWindow(SDL_Window* window) { window_ = window; }
    bool event(const SDL_Event& event);
    bool capture(const Console& c);
    void update();
    void draw(const Console& c, Rect box, TestInput input, bool blocked);
    Metrics report() const;
    bool busy() const { return audio_.valid(); }

private:
    enum class Screen { menu, pixels, keyboard };
    void start(int row);
    void back();
    void matrix(const Console& c);
    SDL_Window* window_ = nullptr;
    bool restoreWindow_ = false;
    Screen screen_ = Screen::menu;
    int row_ = 0, pixel_ = 0, output_ = 0, playing_ = -1;
    std::bitset<6> colors_;
    Keys keys_;
    std::array<std::string, 5> observations_{};
    std::array<std::string, 3> played_{}, devices_{};
    std::vector<std::string> outputs_{"Default output"};
    std::future<std::string> audio_;
    std::string message_;
    bool scanned_ = false;
};
} // namespace siliconoscopy::ui
