# Project Alpha — Technical Design Document

**Status:** Backtesting complete · Paper trading active · Pre-live
**Goal:** Deploy a systematic options strategy on NSE that beats index returns net of all costs.

---

## What this is

A production-grade C++26 quantitative trading stack for the Indian options market. Two halves:

1. **Backtesting engine** — event-driven simulator over 6+ years of intraday NIFTY option-chain and spot data. Runs a full 333-expiry-day backtest (~60K CSV files, 8.8 GB) in about 4 seconds on an Apple M4 (Release build, warm page cache) via mmap + `std::from_chars` + parallel per-file parsing. The data directory is listed once per run; listing it once per day had made the run take about 11 seconds.
2. **Data pipeline** — Zerodha Kite Connect ingestion (auth, instrument registry, daily chain fetch) feeding a TrueData-format archive. Daily automation via launchd.

```
TrueData (2020 → present) ─┐
                            ├─→ Backtest Engine ─→ trades.csv, summary.csv
Kite Connect (live, daily) ─┘    ├─ BarMerger (spot + chain)        │
                                 ├─ IronButterflyStrategy           ├─→ Bootstrap CI
                                 ├─ ExecutionSimulator (slip/tax)   ├─→ Robustness grid
                                 └─ Kill-switch + risk guards       └─→ Margin/ROI analyzer
```

---

## Current Strategy (canonical: `final_v4`)

| Parameter | Value | Why |
|---|---|---|
| Instrument | NIFTY 50 ATM straddle (short CE + PE) | Only surviving 0DTE weekly post-SEBI Nov 2024 |
| Entry | 9:30 IST | First 15 min skipped — opening auction noise |
| Exit | 14:00 IST | Sharpe-optimal; holding later doubles MaxDD |
| Stop loss | 100% of credit | Swept 20–200%; 100% optimal |
| Profit target | 70% captured | Swept 0–100%; 70% optimal |
| VIX gate | [15, 27] | Floor: thin premium below; cap: tail risk above |
| Gap filter | 1.2% vs **previous trading day** close | Compares overnight gap correctly (see note below) |
| VIX lot scaling | 2 lots if VIX ≥ 20, else 1 | Adds ~₹28K over 6 years |
| Kill switch | ₹10K MTM loss | Backstop; fired 7× in corrected backtest |

### Results (Jan 2020 – May 2026)

| Metric | Value |
|---|---|
| Expiry weeks | 333 |
| Trades | 146 |
| No-entry weeks | 184 (VIX or gap filter) |
| Win rate | 71.9% |
| Total net P&L | ₹1,21,466 |
| EV / trade | ₹832 |
| Sharpe (capital-deployed, weekly) | 0.82 |
| Max drawdown | ₹35,285 (longest stretch below the prior equity peak: 143 expiry weeks, about 2.7 years) |
| P(losing year) — bootstrap | 19.8% |

### Robustness

5×5 grid sweeping VIX floor [13–17] × gap threshold [0.8%–2.0%]:
- **25/25 cells profitable** — alpha is real, not parameter-specific
- 23/25 cells Sharpe > 0.5 — the strategy is a plateau, not a spike
- Verdict: **ROBUST**

### What changed from earlier versions

Two methodology bugs were caught and corrected mid-research:

1. **Sharpe inflation (~2.4×)** — early Sharpe of 2.98 used the 65-trade subset with √52 annualization, compressing 6 years to ~1.25. Corrected to use the full weekly series (zero-padded for no-entry weeks). True Sharpe = 0.82.

2. **Gap filter bug** — `prev_spot_close` was tracked as the *previous expiry day's* close (a week prior), not the *previous trading day's* close. The filter was comparing week-over-week moves, not overnight gaps. Now uses `SpotLoader::prev_close_before()` which finds the actual previous trading day. Trade count rose from 65 → 146 with the corrected filter.

Both lessons reinforce the validation framework: bootstrap CI + robustness grid + walk-forward catches drift that point estimates miss.

### Honest economic picture

On ₹3.5L capital with margin held in LIQUIDBEES (NSE-accepted collateral earning ~7.5%):

```
LIQUIDBEES baseline:           ₹26,250/yr   (7.5%)
Strategy alpha on top:         ₹17,352/yr
Combined:                      ₹43,602/yr   (~12.5%)
```

Roughly index-matching. Not transformative — this is a mechanical theta-harvesting overlay, not a primary income stream. Whether it's worth operating depends on whether it scales (more lots, more strategies) and whether it generalizes (other underlyings).

---

## Next Steps — Building a Viable Deployable Strategy

The current strategy works but barely beats the index. To make this genuinely worth deploying as an income strategy, we need higher absolute returns *and* lower drawdown variance. The path:

### 1. Iron condor sweep (immediate, no new infra)

The single highest-leverage change. Switching from naked straddle to iron condor:
- Defined-risk structure → SEBI margin reduction of ~40–50%
- Same capital → ~2× lots → ~2× incremental P&L
- Engine already supports it via `wing_width` parameter

**Action:** Sweep `wing_width` from 50 to 300 in 50-pt steps against `final_v4` config. Identify the wing width that maximizes ₹/margin while keeping MaxDD < 10% of capital. Establish a `final_v5` canonical config.

### 2. Live execution module

Once `final_v5` is locked, build the live trading layer.

```
07:30 IST  Pre-market check
  ├─ India VIX in [15, 27]?
  ├─ NIFTY futures gap vs prev close < 1.2%?
  └─ Telegram: "TRADE" or "SKIP"

09:30 IST  Entry
  ├─ Capture ATM strike from spot at 9:30
  ├─ Place limit-sell on CE + CE wing + PE + PE wing
  ├─ Confirm fills, log credit
  └─ Telegram: entry confirmation

09:30 → 14:00 IST  Monitoring (1-min poll)
  ├─ Stop loss: combined premium > 2× entry → market exit
  ├─ Profit target: combined < 30% of entry → limit exit
  └─ Kill switch: MTM loss > ₹10K → market exit

14:00 IST  EOD exit
  ├─ Limit-buy close on all open legs
  ├─ Compute net P&L (gross − taxes)
  └─ Telegram: P&L summary + append data/live_trades.csv
```

**Components to build:**
- `src/zerodha/ws/kite_ticker.{hpp,cpp}` — WebSocket v3 live feed
- `src/zerodha/auth/totp_provider.{hpp,cpp}` — automated TOTP login
- `src/zerodha/orders/order_manager.{hpp,cpp}` — limit/market orders, fill tracking
- `src/live/pre_trade_check.{hpp,cpp}` — same filter logic as backtest, reused
- `src/live/live_runner.{hpp,cpp}` — strategy execution against real fills
- `src/live/telegram_notifier.{hpp,cpp}` — alerts for entry, exit, P&L, errors

**Hard-coded risk guards (not config):**
- Max position size capped at 1 lot regardless of VIX scaling (until proven)
- Manual kill: `kill -USR1 <pid>` → immediate market close of all legs
- No entry if account balance < ₹3L
- Retry failed orders max 2× → halt and alert

### 3. Paper trading bridge

Until capital and live module are ready, run a paper trade every Tuesday:
1. Morning of expiry: log VIX, gap, ATM strike, predicted entry
2. Watch actual market: log actual ATM credit at 9:30, actual straddle value at 14:00
3. After close: run `chains_to_truedata.py` on that day, then backtest it alone
4. Compare engine prediction to actual outcome — quantify execution slippage delta

**Success criteria for go-live:** 8+ paper trades, win rate within 1σ of backtest (≥ 65%), no systematic slippage surprise > ₹100/unit.

### 4. Capital accumulation (parallel)

| Current | Target | Gap |
|---|---|---|
| ~₹2L | ₹3.5L minimum | ₹1.5L |
| | ₹4–5L comfortable | ₹2–3L |

Hold in LIQUIDBEES; add savings monthly.

### 5. Expand the strategy basket (post go-live)

Single-strategy alpha is fragile. To genuinely beat the index by a margin worth running this for:

- **BANKNIFTY monthly straddle** — last Thursday of every month. Premiums 2–3× larger per lot. Survived the SEBI weekly circular. *Blocked on historical options data acquisition.*
- **NIFTY iron condor at different DTE** — 2–3 DTE entry with adjustments (delta hedging, strike rolling). Requires engine changes for adjustment logic.
- **SENSEX 0DTE** — BSE alternative venue with similar VRP characteristics. Different volatility regime — separate backtest.

The end-state is ≥ 2 uncorrelated theta streams running on the same capital pool, each with its own filter and exit logic, sharing risk guards and execution infrastructure.

### Go/no-go before first live trade

- [ ] `final_v5` iron condor config validated by bootstrap + robustness grid
- [ ] 8+ paper trades logged, win rate consistent with backtest
- [ ] Live execution module dry-run tested (place + cancel orders before fill)
- [ ] VPS provisioned (Mumbai/Singapore), systemd service, Telegram verified
- [ ] ₹3.5L+ in Zerodha account, ₹2L+ in LIQUIDBEES
- [ ] One manual end-to-end trade — enter, monitor, exit — to know the flow before automating

---

## Build & Setup

See [README.md](README.md) for build, dependencies, and CLI usage. Credentials go in `.env` (never committed); session token cached in `data/.session.json` and refreshed via `auth` command.

Daily ingestion runs via launchd: `scripts/com.projectalpha.daily.plist` fires `caffeinate -i ./scripts/daily-fetch.sh` at 09:15 IST Mon–Fri.
