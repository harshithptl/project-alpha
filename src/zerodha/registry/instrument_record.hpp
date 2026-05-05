#pragma once
#include <cstdint>
#include <string>

namespace alpha::registry {

// One row from the Kite instruments CSV.
// CSV column order: instrument_token, exchange_token, tradingsymbol, name,
//   last_price, expiry, strike, tick_size, lot_size, instrument_type, segment, exchange
struct InstrumentRecord {
    int32_t     instrument_token {0};
    int32_t     exchange_token   {0};
    std::string tradingsymbol;
    std::string name;             // "NIFTY", "BANKNIFTY", etc; empty for some contracts
    float       last_price       {0.f};
    std::string expiry;           // "YYYY-MM-DD" or empty string for equities
    float       strike           {0.f};
    float       tick_size        {0.f};
    int32_t     lot_size         {0};
    std::string instrument_type;  // "EQ", "FUT", "CE", "PE"
    std::string segment;          // "NFO-OPT", "NFO-FUT", "NSE", etc.
    std::string exchange;         // "NFO", "NSE", "BSE", etc.
};

} // namespace alpha::registry
