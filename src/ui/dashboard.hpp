#pragma once

#include "ui/console.hpp"
#include <array>
#include <future>

namespace siliconoscopy {

class Dashboard {
public:
    explicit Dashboard(const std::filesystem::path& fonts);
    bool draw(Sampler& sampler);
    bool animating() const { return section_ == 1 || exportJob_.valid(); }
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
    std::future<std::filesystem::path> exportJob_;
};

} // namespace siliconoscopy
