#pragma once

#include <string_view>

#include "jamtui/core/provider.hpp"
#include "jamtui/net/DeezerProvider.hpp"
#include "jamtui/net/JamendoProvider.hpp"
#include "jamtui/net/RadioProvider.hpp"

namespace jamtui {

using AnyProvider = ProviderVariant<JamendoProvider, DeezerProvider, RadioProvider>;

// name: "jamendo" | "deezer" | "radio" (case-insensitive). Jamendo needs a non-empty client id.
[[nodiscard]] Result<AnyProvider> makeProvider(std::string_view name, std::string_view jamendoClientId);

}  // namespace jamtui
