#include "tax_calculator.hpp"

namespace alpha::backtest {

// Iron butterfly leg order: [0]=sell_ce, [1]=sell_pe, [2]=buy_ce, [3]=buy_pe
//
// STT (0.0625%): charged when SELLING options.
//   Entry: legs[0,1] sold → STT on their entry turnover.
//   Exit:  legs[2,3] sell to close → STT on their exit turnover.
//
// Stamp (0.003%): charged when BUYING options.
//   Entry: legs[2,3] bought → stamp on their entry turnover.
//   Exit:  legs[0,1] bought back → stamp on their exit turnover.
//
// Exchange (0.053%) + SEBI (₹10/crore): charged on ALL turnover (all 8 transactions).
// Brokerage: ₹20 × 8 orders = ₹160 flat.
// GST (18%): on (brokerage + exchange + sebi).

TaxBreakdown TaxCalculator::compute(const Trade& t) const noexcept {
    float sell_to = 0, buy_to = 0, total_to = 0;

    for (int i = 0; i < 4; ++i) {
        const auto& leg   = t.legs[i];
        const float eto   = leg.entry_turnover();
        const float xto   = leg.exit_turnover();
        total_to         += eto + xto;

        if (leg.is_short()) {   // legs[0,1]: sold at entry, bought back at exit
            sell_to += eto;
            buy_to  += xto;
        } else {                // legs[2,3]: bought at entry, sold at exit
            buy_to  += eto;
            sell_to += xto;
        }
    }

    TaxBreakdown tb;
    tb.stt       = sell_to  * kSTT;
    tb.exchange  = total_to * kExchange;
    tb.sebi      = total_to * kSEBI;
    tb.stamp     = buy_to   * kStamp;
    tb.brokerage = kBrokerage;
    tb.gst       = (tb.brokerage + tb.exchange + tb.sebi) * kGST;
    return tb;
}

} // namespace alpha::backtest
