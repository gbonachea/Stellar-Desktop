#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace desktop::display {

struct ModeInfo {
    std::uint32_t id{0};
    int width{0};
    int height{0};
    double refresh{0.0};
};

struct OutputInfo {
    std::string name;
    bool connected{false};
    bool enabled{false};
    bool primary{false};
    std::uint32_t crtc{0};
    int x{0};
    int y{0};
    int rotation{1};
    ModeInfo current;
    std::vector<ModeInfo> modes;
};

struct OutputConfig {
    std::string name;
    bool enabled{false};
    std::uint32_t mode_id{0};
    int x{0};
    int y{0};
    int rotation{1};
    bool primary{false};
};

/// XRandR client used by the Display page. Mutations are applied immediately;
/// the caller is responsible for the 15 second confirmation window.
class DisplayService {
public:
    DisplayService();

    bool available() const;
    std::vector<OutputInfo> outputs() const;
    std::vector<OutputConfig> snapshot() const;
    bool apply(const std::vector<OutputConfig>& config, std::string& error);

private:
    std::vector<OutputInfo> read_outputs() const;
};

} // namespace desktop::display
