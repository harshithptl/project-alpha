#pragma once
#include <cstdint>

namespace alpha::fetcher {

// Plain data struct — maps 1:1 to the Arrow schema columns written to Parquet.
// float32 is sufficient for option chain price data (NSE prices fit in 24 bits of mantissa).
// 32 bytes, no padding — int64 followed by six 4-byte fields, naturally aligned.
struct CandleRecord {
    int64_t  timestamp_ms;  // UTC epoch milliseconds
    float    open;
    float    high;
    float    low;
    float    close;
    int32_t  volume;        // contracts traded in this 1-minute candle
    int32_t  oi;            // open interest at candle close; 0 if not requested
};
static_assert(sizeof(CandleRecord) == 32);

} // namespace alpha::fetcher
