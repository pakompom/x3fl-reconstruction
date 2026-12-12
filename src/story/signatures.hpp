#pragma once

#include "runtime.hpp"

namespace x3::vfs {
class AssetStore;
}

namespace x3::story {

std::optional<std::string> verifyData(std::span<const std::uint8_t> data, std::string_view signature,
                                      std::span<const std::uint8_t> publicKey);
bool verifyStory(const vfs::AssetStore& assets, std::span<const std::uint8_t> normalizedImage);

using StatsSigner = std::function<std::optional<std::string>(std::string_view)>;
std::optional<NativeResult> dispatchSignatureCommand(const Program& program, const vfs::AssetStore& assets,
                                                     std::uint16_t command, std::span<const Value> arguments,
                                                     const StatsSigner& signer);

} // namespace x3::story
