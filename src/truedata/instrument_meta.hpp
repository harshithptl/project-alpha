#pragma once
#include <chrono>
#include <cstdint>
#include <string>

namespace alpha::truedata {

enum class OptionType : uint8_t { CE = 0, PE = 1 };

struct InstrumentMeta {
    std::string                 underlying;   // e.g. "NIFTY"
    std::chrono::year_month_day expiry;
    float                       strike;
    OptionType                  option_type;
};

} // namespace alpha::truedata
