#!/usr/bin/env bash
# Shared base: binary path, data directories, and backtest date range.
# Source this from every sweep script instead of repeating these five lines.

BINARY="./build/alpha-ingest"
TRUEDATA="data/trueData"
SPOT="data/spot"
FROM="2020-01-02"
TO="2026-05-12"
