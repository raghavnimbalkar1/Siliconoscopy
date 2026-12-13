#include "collectors/temperature.hpp"

#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace std::chrono_literals;
using namespace siliconoscopy;
namespace fs = std::filesystem;

namespace {
void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

// Each run owns a private directory under the CTest working directory.
struct Fixture {
    const fs::path root = "temperature-test-" + std::to_string(Clock::now().time_since_epoch().count());
    const fs::path input = root / "sys/class/hwmon/hwmon0/temp1_input";

    Fixture() {
        check(fs::create_directory(root), "Fixture already exists");
        fs::create_directories(input.parent_path());
    }
    ~Fixture() {
        std::error_code ignored;
        fs::remove_all(root, ignored);
    }
    void write(const char* value) const {
        std::ofstream(root / "next") << value << '\n';
        fs::rename(root / "next", input);
    }
};

template<class Predicate>
auto awaitReading(const TemperatureSampler& sampler, Predicate ready) {
    const auto deadline = Clock::now() + 3s;
    do {
        auto sample = sampler.snapshot();
        if (!sample->history.empty() && ready(*sample)) return sample;
        std::this_thread::sleep_for(10ms);
    } while (Clock::now() < deadline);
    throw std::runtime_error("Timed out waiting for a reading");
}
} // namespace

int main() try {
    Fixture fixture;
    fixture.write("42500");
    auto sampler = std::make_unique<TemperatureSampler>(fixture.root);
    auto original = awaitReading(*sampler, [](auto& data) { return data.history.back().celsius == 42.5; });

    fixture.write("47300");
    awaitReading(*sampler, [](auto& data) { return data.history.back().celsius == 47.3; });
    check(original->history.back().celsius == 42.5, "An earlier snapshot changed");

    fs::remove(fixture.input);
    auto missing = awaitReading(*sampler, [](auto& data) { return data.error == "Sensor unavailable"; });
    check(!missing->history.back().celsius, "Missing sensor should leave a gap");
    fixture.write("42xyz");
    auto invalid = awaitReading(*sampler, [](auto& data) { return data.error == "Invalid sensor value"; });
    check(!invalid->history.back().celsius, "Malformed reading should leave a gap");
    fixture.write("0");
    awaitReading(*sampler, [](auto& data) { return data.error.empty() && data.history.back().celsius == 0; });

    sampler->delayFiveSeconds();
    auto paused = awaitReading(*sampler, [](auto& data) { return data.resumeAt > Clock::now(); });
    sampler.reset();
    check(Clock::now() < paused->resumeAt, "Shutdown waited for the full delay");
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
