#pragma once

#include "ui/console.hpp"
#include "ui/hardware.hpp"
#include "ui/stress.hpp"
#include <array>
#include <atomic>
#include <future>

namespace siliconoscopy {

class Dashboard {
public:
    explicit Dashboard(const std::filesystem::path& fonts);
    bool draw(Sampler& sampler);
    void setWindow(SDL_Window* window) { hardware_.setWindow(window); }
    bool event(const SDL_Event& event) { return hardware_.event(event); }
    bool animating() const {
        return section_ == 1 || exportJob_.valid() || readJob_.valid() || stress_.active() || hardware_.busy();
    }
    std::string_view selectedSource() const { return focus_[section_].source; }

private:
    struct Focus {
        int row = 0;
        int first = 0;
        std::string label;
        std::string source;
    };
    struct Dialog {
        std::string title;
        std::string message;
        std::string copyText;
        bool error = false;
    };

    void exportReport(const std::shared_ptr<const Telemetry>& snapshot, bool requested);
    void dialog(const ui::Console& console);

    std::array<ImFont*, 5> fonts_;
    int section_ = 0;
    std::array<Focus, 6> focus_;
    std::optional<Dialog> dialog_;
    std::atomic_bool stopRead_{false};
    std::future<std::string> readJob_;
    struct Export {
        std::filesystem::path folder;
        std::string usb;
        std::string sampledAt;
    };
    std::future<Export> exportJob_;
    ui::Hardware hardware_;
    ui::Stress stress_;
};

} // namespace siliconoscopy
