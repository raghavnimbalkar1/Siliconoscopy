#pragma once

#include "app/sampler.hpp"
#include <imgui.h>
#include <future>

namespace siliconoscopy {

class Dashboard {
public:
    explicit Dashboard(const std::filesystem::path& fonts);
    bool draw(Sampler& sampler);

private:
    void chart(const Telemetry& data, Sampler& sampler, ImVec2 origin, ImVec2 size);
    void facts(const Capture& capture, ImVec2 origin, float width);
    void exportButton(const std::shared_ptr<const Telemetry>& snapshot, ImVec2 origin);

    std::future<std::filesystem::path> exportJob_;
    std::string exportMessage_;
    std::string exportPath_;
    std::string sensorSource_;
    int page_ = 0;
    ImFont* regular_;
    ImFont* bold_;
    ImFont* heading_;
    ImFont* number_;
    int selected_ = 0;
};

} // namespace siliconoscopy
