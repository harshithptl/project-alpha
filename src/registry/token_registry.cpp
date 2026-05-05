#include "token_registry.hpp"
#include <sqlite3.h>
#include <spdlog/spdlog.h>
#include <stdexcept>
#include <format>

namespace alpha::registry {

// ── RAII deleters ─────────────────────────────────────────────────────────────

void TokenRegistry::DbDeleter::operator()(sqlite3* db) const noexcept {
    sqlite3_close(db);
}
void TokenRegistry::StmtDeleter::operator()(sqlite3_stmt* s) const noexcept {
    sqlite3_finalize(s);
}

// ── Schema ────────────────────────────────────────────────────────────────────

static constexpr const char* kSchema = R"sql(
PRAGMA journal_mode = WAL;
PRAGMA synchronous  = NORMAL;
PRAGMA foreign_keys = ON;

CREATE TABLE IF NOT EXISTS instruments (
    tradingsymbol     TEXT    NOT NULL,
    exchange          TEXT    NOT NULL,
    instrument_token  INTEGER NOT NULL,
    exchange_token    INTEGER NOT NULL DEFAULT 0,
    name              TEXT    NOT NULL DEFAULT '',
    last_price        REAL    NOT NULL DEFAULT 0,
    expiry            TEXT    NOT NULL DEFAULT '',
    strike            REAL    NOT NULL DEFAULT 0,
    tick_size         REAL    NOT NULL DEFAULT 0,
    lot_size          INTEGER NOT NULL DEFAULT 0,
    instrument_type   TEXT    NOT NULL,
    segment           TEXT    NOT NULL DEFAULT '',
    archived_on       TEXT    NOT NULL,
    PRIMARY KEY (tradingsymbol, exchange)
) STRICT;

CREATE INDEX IF NOT EXISTS idx_name_expiry
    ON instruments (name, expiry, instrument_type);

CREATE INDEX IF NOT EXISTS idx_token
    ON instruments (instrument_token);
)sql";

// ── Construction ──────────────────────────────────────────────────────────────

TokenRegistry::TokenRegistry(const std::filesystem::path& db_path) {
    std::filesystem::create_directories(db_path.parent_path());

    sqlite3* raw = nullptr;
    if (sqlite3_open(db_path.string().c_str(), &raw) != SQLITE_OK)
        throw std::runtime_error(
            std::format("Cannot open registry DB at {}: {}",
                        db_path.string(), sqlite3_errmsg(raw)));
    db_.reset(raw);

    char* errmsg = nullptr;
    if (sqlite3_exec(db_.get(), kSchema, nullptr, nullptr, &errmsg) != SQLITE_OK) {
        std::string msg = errmsg ? errmsg : "unknown error";
        sqlite3_free(errmsg);
        throw std::runtime_error("TokenRegistry schema init failed: " + msg);
    }

    prepare_statements();
    spdlog::debug("TokenRegistry opened: {}", db_path.string());
}

void TokenRegistry::prepare_statements() {
    auto prepare = [this](const char* sql) -> StmtHandle {
        sqlite3_stmt* s = nullptr;
        if (sqlite3_prepare_v2(db_.get(), sql, -1, &s, nullptr) != SQLITE_OK)
            throw std::runtime_error(
                std::format("sqlite3_prepare failed: {}", sqlite3_errmsg(db_.get())));
        return StmtHandle{s};
    };

    stmt_upsert_ = prepare(R"sql(
        INSERT INTO instruments
            (tradingsymbol, exchange, instrument_token, exchange_token, name,
             last_price, expiry, strike, tick_size, lot_size,
             instrument_type, segment, archived_on)
        VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?)
        ON CONFLICT(tradingsymbol, exchange)
        DO UPDATE SET
            instrument_token = excluded.instrument_token,
            exchange_token   = excluded.exchange_token,
            name             = excluded.name,
            last_price       = excluded.last_price,
            expiry           = excluded.expiry,
            strike           = excluded.strike,
            tick_size        = excluded.tick_size,
            lot_size         = excluded.lot_size,
            instrument_type  = excluded.instrument_type,
            segment          = excluded.segment,
            archived_on      = excluded.archived_on;
    )sql");

    stmt_get_token_ = prepare(R"sql(
        SELECT instrument_token FROM instruments
        WHERE tradingsymbol = ? AND exchange = ?
        LIMIT 1;
    )sql");

    stmt_get_strikes_ = prepare(R"sql(
        SELECT instrument_token, exchange_token, tradingsymbol, name,
               last_price, expiry, strike, tick_size, lot_size,
               instrument_type, segment, exchange
        FROM   instruments
        WHERE  expiry = ?
          AND  instrument_type IN ('CE', 'PE')
          AND  (name = ? OR tradingsymbol LIKE ? || '%')
        ORDER  BY strike ASC, instrument_type ASC;
    )sql");

    stmt_get_expiries_ = prepare(R"sql(
        SELECT DISTINCT expiry FROM instruments
        WHERE  expiry != ''
          AND  instrument_type IN ('CE', 'PE')
          AND  (name = ? OR tradingsymbol LIKE ? || '%')
        ORDER  BY expiry ASC;
    )sql");

    stmt_count_ = prepare("SELECT COUNT(*) FROM instruments;");
}

// ── Write ─────────────────────────────────────────────────────────────────────

std::expected<int64_t, Error>
TokenRegistry::upsert(std::span<const InstrumentRecord> records,
                      std::string_view archived_on) {
    if (records.empty()) return int64_t{0};

    sqlite3_exec(db_.get(), "BEGIN;", nullptr, nullptr, nullptr);

    auto* stmt = stmt_upsert_.get();
    int64_t count = 0;

    for (const auto& r : records) {
        sqlite3_reset(stmt);
        sqlite3_bind_text(stmt,  1, r.tradingsymbol.c_str(),   -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt,  2, r.exchange.c_str(),         -1, SQLITE_STATIC);
        sqlite3_bind_int (stmt,  3, r.instrument_token);
        sqlite3_bind_int (stmt,  4, r.exchange_token);
        sqlite3_bind_text(stmt,  5, r.name.c_str(),             -1, SQLITE_STATIC);
        sqlite3_bind_double(stmt,6, static_cast<double>(r.last_price));
        sqlite3_bind_text(stmt,  7, r.expiry.c_str(),           -1, SQLITE_STATIC);
        sqlite3_bind_double(stmt,8, static_cast<double>(r.strike));
        sqlite3_bind_double(stmt,9, static_cast<double>(r.tick_size));
        sqlite3_bind_int (stmt, 10, r.lot_size);
        sqlite3_bind_text(stmt, 11, r.instrument_type.c_str(),  -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 12, r.segment.c_str(),          -1, SQLITE_STATIC);
        sqlite3_bind_text(stmt, 13, archived_on.data(),
                          static_cast<int>(archived_on.size()), SQLITE_STATIC);

        if (sqlite3_step(stmt) != SQLITE_DONE) {
            spdlog::warn("upsert failed for {}: {}",
                         r.tradingsymbol, sqlite3_errmsg(db_.get()));
        } else {
            ++count;
        }
    }

    sqlite3_exec(db_.get(), "COMMIT;", nullptr, nullptr, nullptr);
    spdlog::debug("Upserted {} / {} records into registry", count, records.size());
    return count;
}

// ── Read ──────────────────────────────────────────────────────────────────────

std::expected<int32_t, Error>
TokenRegistry::get_token(std::string_view tradingsymbol,
                         std::string_view exchange) const {
    auto* stmt = stmt_get_token_.get();
    sqlite3_reset(stmt);
    sqlite3_bind_text(stmt, 1, tradingsymbol.data(),
                      static_cast<int>(tradingsymbol.size()), SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, exchange.data(),
                      static_cast<int>(exchange.size()), SQLITE_STATIC);

    if (sqlite3_step(stmt) != SQLITE_ROW)
        return std::unexpected(Error{
            Error::Code::io_file_not_found,
            std::format("No token for {}/{}", tradingsymbol, exchange)});

    return static_cast<int32_t>(sqlite3_column_int(stmt, 0));
}

static InstrumentRecord row_to_record(sqlite3_stmt* stmt) {
    auto col_text = [&](int i) -> std::string {
        const auto* p = reinterpret_cast<const char*>(sqlite3_column_text(stmt, i));
        return p ? std::string(p) : std::string{};
    };
    InstrumentRecord r;
    r.instrument_token = sqlite3_column_int(stmt, 0);
    r.exchange_token   = sqlite3_column_int(stmt, 1);
    r.tradingsymbol    = col_text(2);
    r.name             = col_text(3);
    r.last_price       = static_cast<float>(sqlite3_column_double(stmt, 4));
    r.expiry           = col_text(5);
    r.strike           = static_cast<float>(sqlite3_column_double(stmt, 6));
    r.tick_size        = static_cast<float>(sqlite3_column_double(stmt, 7));
    r.lot_size         = sqlite3_column_int(stmt, 8);
    r.instrument_type  = col_text(9);
    r.segment          = col_text(10);
    r.exchange         = col_text(11);
    return r;
}

std::expected<std::vector<InstrumentRecord>, Error>
TokenRegistry::get_strikes(std::string_view expiry_date,
                            std::string_view underlying) const {
    auto* stmt = stmt_get_strikes_.get();
    sqlite3_reset(stmt);
    sqlite3_bind_text(stmt, 1, expiry_date.data(),
                      static_cast<int>(expiry_date.size()),  SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, underlying.data(),
                      static_cast<int>(underlying.size()),   SQLITE_STATIC);
    sqlite3_bind_text(stmt, 3, underlying.data(),
                      static_cast<int>(underlying.size()),   SQLITE_STATIC);

    std::vector<InstrumentRecord> results;
    while (sqlite3_step(stmt) == SQLITE_ROW)
        results.push_back(row_to_record(stmt));

    return results;
}

std::expected<std::vector<std::string>, Error>
TokenRegistry::get_expiry_dates(std::string_view underlying) const {
    auto* stmt = stmt_get_expiries_.get();
    sqlite3_reset(stmt);
    sqlite3_bind_text(stmt, 1, underlying.data(),
                      static_cast<int>(underlying.size()), SQLITE_STATIC);
    sqlite3_bind_text(stmt, 2, underlying.data(),
                      static_cast<int>(underlying.size()), SQLITE_STATIC);

    std::vector<std::string> dates;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        const auto* p = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
        if (p) dates.emplace_back(p);
    }
    return dates;
}

int64_t TokenRegistry::count() const noexcept {
    auto* stmt = stmt_count_.get();
    sqlite3_reset(stmt);
    if (sqlite3_step(stmt) != SQLITE_ROW) return -1;
    return sqlite3_column_int64(stmt, 0);
}

} // namespace alpha::registry
