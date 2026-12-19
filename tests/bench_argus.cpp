#include <algorithm>
#include <chrono>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <random>
#include <string>
#include <vector>
#include "stone.h"

static double median(std::vector<double> v) {
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}

int main(int argc, char** argv) {
    std::string path = (argc > 1)
        ? argv[1]
        : "C:/Users/fishministrator/Projects/argus-dlgn-v1/gemini/xcomp_cache/exp6_popcount64_surgery_480k.stb";

    auto t0 = std::chrono::steady_clock::now();
    Stone st(path);
    auto t1 = std::chrono::steady_clock::now();
    double load_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

    const uint32_t nIn = st.stbHeader.amountOfInputs;
    const uint32_t nOut = st.stbHeader.amountOfOutputs;
    const uint32_t nGates = st.stbHeader.amountOfGates - nIn;
    std::cout << "Loaded " << path << " in " << std::fixed << std::setprecision(1) << load_ms << " ms\n";
    std::cout << "  inputs=" << nIn << " outputs=" << nOut << " gates=" << nGates
              << " active=" << st.active_gate_count()
              << " live_slots=" << st.live_wire_slots()
              << " u16=" << (st.uses_u16_slots() ? "yes" : "no")
              << " K=" << (int)st.stbHeader.LUTK << "\n";

    std::mt19937_64 rng(42);
    const size_t B = 32;
    std::vector<uint8_t> in_row(B * nIn);
    for (size_t s = 0; s < B; ++s) {
        for (uint32_t i = 0; i < nIn; ++i) {
            in_row[s * nIn + i] = static_cast<uint8_t>(rng() & 1ULL);
        }
    }

    // Correctness hash + parity check between 1-sample and 32-sample inference_batch()
    std::vector<uint8_t> out_row(B * nOut, 0);
    std::vector<uint8_t> out_one(nOut, 0);
    st.inference_batch(in_row.data(), B, out_row.data());
    uint64_t hash = 1469598103934665603ULL;
    size_t mismatches = 0;
    for (size_t s = 0; s < B; ++s) {
        st.inference_batch(in_row.data() + s * nIn, 1, out_one.data());
        for (uint32_t o = 0; o < nOut; ++o) {
            uint8_t b_sc = out_one[o] & 1U;
            uint8_t b_ba = out_row[s * nOut + o] & 1U;
            if (b_sc != b_ba) mismatches++;
            hash ^= b_sc;
            hash *= 1099511628211ULL;
        }
    }
    std::cout << "  parity(1-sample vs batch-32)=" << mismatches << "/" << (B * nOut)
              << " | fnv64=0x" << std::hex << hash << std::dec << "\n";

    // 1. Single-sample latency: inference_batch(..., 1, ...)
    const int N_SINGLE = 40;
    std::vector<double> lat_single;
    lat_single.reserve(N_SINGLE);
    for (int i = 0; i < 5; ++i) st.inference_batch(in_row.data() + (i % B) * nIn, 1, out_one.data());
    for (int i = 0; i < N_SINGLE; ++i) {
        auto s0 = std::chrono::steady_clock::now();
        st.inference_batch(in_row.data() + (i % B) * nIn, 1, out_one.data());
        auto s1 = std::chrono::steady_clock::now();
        lat_single.push_back(std::chrono::duration<double, std::micro>(s1 - s0).count());
    }
    double single_mean = std::accumulate(lat_single.begin(), lat_single.end(), 0.0) / N_SINGLE;
    double single_p50 = median(lat_single);

    // 2. Batch-32 row-major: inference_batch(..., 32, ...)
    const int N_BATCH = 40;
    std::vector<double> lat_batch;
    lat_batch.reserve(N_BATCH);
    for (int i = 0; i < 5; ++i) st.inference_batch(in_row.data(), B, out_row.data());
    for (int i = 0; i < N_BATCH; ++i) {
        auto s0 = std::chrono::steady_clock::now();
        st.inference_batch(in_row.data(), B, out_row.data());
        auto s1 = std::chrono::steady_clock::now();
        lat_batch.push_back(std::chrono::duration<double, std::micro>(s1 - s0).count());
    }
    double ba_mean = std::accumulate(lat_batch.begin(), lat_batch.end(), 0.0) / N_BATCH;
    double ba_p50 = median(lat_batch);

    std::cout << std::fixed << std::setprecision(1);
    std::cout << "  [1-sample inference_batch]  mean=" << single_mean << " us (" << single_mean / 1000.0 << " ms) | p50=" << single_p50 << " us\n";
    std::cout << "  [32-row   inference_batch]  mean=" << ba_mean << " us (" << ba_mean / 32.0 << " us/rec) | p50=" << ba_p50 << " us\n";
    return mismatches ? 1 : 0;
}
