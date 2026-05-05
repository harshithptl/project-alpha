#pragma once
#include "instrument_record.hpp"
#include "../../core/error.hpp"
#include <expected>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct sqlite3;       // forward-declare to avoid pulling in the header everywhere
struct sqlite3_stmt;

namespace alpha::registry {

// SQLite-backed store for instrument records.
//
// Primary key: (tradingsymbol, exchange)  ← stable across time
// The numeric instrument_token is stored but NOT used as PK because Zerodha
// documents that tokens may be reused for different contracts after expiry.
//
// The registry accumulates rows; expired contracts are never deleted — their
// last-known token remains available for historical_data() queries.
class TokenRegistry {
    struct DbDeleter   { void operator()(sqlite3*      db) const noexcept; };
    struct StmtDeleter { void operator()(sqlite3_stmt* s)  const noexcept; };

    using DbHandle   = std::unique_ptr<sqlite3,      DbDeleter>;
    using StmtHandle = std::unique_ptr<sqlite3_stmt, StmtDeleter>;

    DbHandle db_;

    // Prepared statements — compiled once, reused for every row in a batch.
    StmtHandle stmt_upsert_;
    StmtHandle stmt_get_token_;
    StmtHandle stmt_get_strikes_;
    StmtHandle stmt_get_expiries_;
    StmtHandle stmt_count_;

    void prepare_statements();

public:
    explicit TokenRegistry(const std::filesystem::path& db_path);
    ~TokenRegistry() = default;

    TokenRegistry(const TokenRegistry&)            = delete;
    TokenRegistry& operator=(const TokenRegistry&) = delete;

    // ── Write ─────────────────────────────────────────────────────────────────

    // Upsert a batch of records from a single daily instruments snapshot.
    // archived_on: "YYYY-MM-DD" — date the snapshot was taken.
    // Returns the number of rows inserted/updated.
    [[nodiscard]] std::expected<int64_t, Error>
    upsert(std::span<const InstrumentRecord> records, std::string_view archived_on);

    // ── Read ──────────────────────────────────────────────────────────────────

    // Returns the instrument_token for the given tradingsymbol.
    [[nodiscard]] std::expected<int32_t, Error>
    get_token(std::string_view tradingsymbol,
              std::string_view exchange = "NFO") const;

    // Returns all CE + PE records for the given expiry date and underlying name.
    // underlying: "NIFTY", "BANKNIFTY", etc.
    [[nodiscard]] std::expected<std::vector<InstrumentRecord>, Error>
    get_strikes(std::string_view expiry_date,
                std::string_view underlying = "NIFTY") const;

    // Returns all distinct expiry dates in ascending order for the given underlying.
    [[nodiscard]] std::expected<std::vector<std::string>, Error>
    get_expiry_dates(std::string_view underlying = "NIFTY") const;

    // Total number of rows in the instruments table.
    [[nodiscard]] int64_t count() const noexcept;
};

} // namespace alpha::registry
