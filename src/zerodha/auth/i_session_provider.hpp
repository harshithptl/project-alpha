#pragma once
#include "session.hpp"
#include "../../core/error.hpp"
#include <expected>

namespace alpha::auth {

// Abstract session provider — decouples all callers from Kite-specific auth details.
// A mock implementation can be injected in tests without any network calls.
class ISessionProvider {
public:
    virtual ~ISessionProvider() = default;

    // Returns a valid Session. Performs interactive re-auth if the current session
    // is absent or expired. Thread-safe; may block on user input during re-auth.
    virtual std::expected<Session, Error> get_session() = 0;

    // Clears the in-memory cache and the persisted session file. Forces fresh auth
    // on the next get_session() call.
    virtual std::expected<void, Error> invalidate() = 0;
};

} // namespace alpha::auth
