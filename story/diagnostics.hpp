#pragma once

#include "../vfs/asset_store.hpp"
#include "runtime.hpp"

namespace x3fl::story {

struct EngineMemoryTotals {
    std::uint32_t allocated;
    std::uint32_t unclassified;
};

void saveProfileData(const Program& program, std::span<const std::uint32_t> hits,
                     const std::filesystem::path& userDirectory);

class Diagnostics {
public:
    std::uint32_t debugMask = 0;
    std::function<std::uint32_t()> profilingFlags;
    std::function<void(std::string_view)> systemMessage;
    std::function<std::uint32_t()> averageFrameRate;
    std::function<EngineMemoryTotals()> memoryTotals;
    std::function<AllocationStatistics(unsigned)> storyAllocationClass;

    void setOutputPath(std::optional<std::filesystem::path> path) {
        output_ = std::move(path);
        lines_ = 0;
    }

    void report(const std::filesystem::path&, std::uint32_t time, std::string_view message);
    std::optional<NativeResult> dispatch(Runtime& runtime, const vfs::AssetStore& assets,
                                         const std::filesystem::path* userDirectory, std::uint32_t time,
                                         std::uint16_t command, std::span<const Value> args);
    std::string taskAddress(const Runtime& runtime, const Task& task, std::size_t bufferSize = 50) const;

private:
    std::optional<std::filesystem::path> output_;
    std::uint32_t previousTime_ = 0;
    std::uint32_t lines_ = 0;
    void append(const std::filesystem::path&, std::uint32_t time, std::string_view line);
    void trace(const vfs::AssetStore&, std::uint32_t time, std::uint32_t mask, std::string_view message);
};

} // namespace x3fl::story
