#pragma once

#include "collectors/temperature.hpp"
#include <imgui.h>
#include <array>
#include <vector>

namespace siliconoscopy {

class Dashboard {
public:
    Dashboard(const std::filesystem::path& fixture, const std::filesystem::path& fonts);
    bool draw(TemperatureSampler& sampler);

private:
    struct Fact {
        std::string label;
        std::string value;
    };
    void temperature(const Telemetry& data, TemperatureSampler& sampler, ImVec2 origin, ImVec2 size);
    void facts(ImVec2 origin, float width);

    std::array<std::vector<Fact>, 6> panels_;
    ImFont* regular_;
    ImFont* bold_;
    ImFont* heading_;
    ImFont* number_;
    int selected_ = 0;
};

} // namespace siliconoscopy
