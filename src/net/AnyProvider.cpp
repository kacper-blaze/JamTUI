#include "jamtui/net/AnyProvider.hpp"

#include <algorithm>
#include <cctype>
#include <string>

namespace jamtui {

Result<AnyProvider> makeProvider(std::string_view name, std::string_view jamendoClientId) {
    std::string lower{name};
    std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    if (lower == "jamendo") {
        if (jamendoClientId.empty()) {
            return fail(ErrorCode::InvalidArgument,
                        "Jamendo needs a client id: use --client-id, the JAMENDO_CLIENT_ID variable or jamtui.conf "
                        "(or try --provider deezer, which needs no key)");
        }
        return AnyProvider{std::in_place_type<JamendoProvider>, std::string{jamendoClientId}};
    }
    if (lower == "deezer") return AnyProvider{std::in_place_type<DeezerProvider>};
    if (lower == "radio") return AnyProvider{std::in_place_type<RadioProvider>};

    return fail(ErrorCode::InvalidArgument,
                "unknown provider '" + std::string{name} + "' (use jamendo, deezer or radio)");
}

}  // namespace jamtui
