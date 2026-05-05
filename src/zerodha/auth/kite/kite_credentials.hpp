#pragma once
#include <string>

namespace alpha::auth::kite {

struct KiteCredentials {
    std::string api_key;
    std::string api_secret;
};

} // namespace alpha::auth::kite
