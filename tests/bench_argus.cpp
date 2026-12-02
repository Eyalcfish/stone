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
    std::vector<uint8_t> in_32(nIn * 32);
    std::vector<std::vector<bool>> in_bool(B, std::vector<bool>(nIn));
    for (size_t s = 0; s < B; ++s) {
        for (uint32_t i = 0; i < nIn; ++i) {
            uint8_t b = static_cast<uint8_t>(rng() & 1ULL);
            in_row[s * nIn + i] = b;
            in_32[static_cast<size_t>(i) * 32 + s] = b;
            in_bool[s][i] = (b != 0);
        }
    }

    // Correctness hash + parity check between scalar inference() and inference_avx2_32()
    std::vector<uint8_t> out_32(nOut * 32, 0);
    st.inference_avx2_32(in_32.data(), out_32.data());
    uint64_t hash = 1469598103934665603ULL;
    size_t mismatches = 0;
    for (size_t s = 0; s < B; ++s) {
        auto out_b = st.inference(in_bool[s]);
        for (uint32_t o = 0; o < nOut; ++o) {
            uint8_t b_sc = out_b[o] ? 1 : 0;
            uint8_t b_ax = out_32[static_cast<size_t>(o) * 32 + s] & 1U;
            if (b_sc != b_ax) mismatches++;
            hash ^= b_sc;
            hash *= 1099511628211ULL;
        }
    }
    std::cout << "  parity(scalar vs avx2_32)=" << mismatches << "/" << (B * nOut)
              << " | fnv64=0x" << std::hex << hash << std::dec << "\n";

    // 1. Single-sample latency (inference)
    const int N_SCALAR = 40;
    std::vector<double> lat_scalar;
    lat_scalar.reserve(N_SCALAR);
    for (int i = 0; i < 5; ++i) st.inference(in_bool[i % B]); // warmup
    for (int i = 0; i < N_SCALAR; ++i) {
        auto s0 = std::chrono::steady_clock::now();
        volatile auto r = st.inference(in_bool[i % B]);
        (void)r;
        auto s1 = std::chrono::steady_clock::now();
        lat_scalar.push_back(std::chrono::duration<double, std::micro>(s1 - s0).count());
    }
    double sc_mean = std::accumulate(lat_scalar.begin(), lat_scalar.end(), 0.0) / N_SCALAR;
    double sc_p50 = median(lat_scalar);

    // 1b. Single-sample zero-alloc inference_u8()
    std::vector<uint8_t> out_u8(nOut, 0);
    std::vector<double> lat_u8;
    lat_u8.reserve(N_SCALAR);
    for (int i = 0; i < 5; ++i) st.inference_u8(in_row.data() + (i % B) * nIn, out_u8.data());
    for (int i = 0; i < N_SCALAR; ++i) {
        auto s0 = std::chrono::steady_clock::now();
        st.inference_u8(in_row.data() + (i % B) * nIn, out_u8.data());
        auto s1 = std::chrono::steady_clock::now();
        lat_u8.push_back(std::chrono::duration<double, std::micro>(s1 - s0).count());
    }
    double u8_mean = std::accumulate(lat_u8.begin(), lat_u8.end(), 0.0) / N_SCALAR;
    double u8_p50 = median(lat_u8);

    // 2. 32-lane AVX2 latency (inference_avx2_32)
    const int N_AVX = 40;
    std::vector<double> lat_avx;
    lat_avx.reserve(N_AVX);
    for (int i = 0; i < 5; ++i) st.inference_avx2_32(in_32.data(), out_32.data());
    for (int i = 0; i < N_AVX; ++i) {
        auto s0 = std::chrono::steady_clock::now();
        st.inference_avx2_32(in_32.data(), out_32.data());
        auto s1 = std::chrono::steady_clock::now();
        lat_avx.push_back(std::chrono::duration<double, std::micro>(s1 - s0).count());
    }
    double ax_mean = std::accumulate(lat_avx.begin(), lat_avx.end(), 0.0) / N_AVX;
    double ax_p50 = median(lat_avx);

    // 3. Batch-32 row-major (inference_batch_avx2)
    std::vector<uint8_t> out_row(B * nOut, 0);
    std::vector<double> lat_batch;
    lat_batch.reserve(N_AVX);
    for (int i = 0; i < 5; ++i) st.inference_batch_avx2(in_row.data(), B, out_row.data());
    for (int i = 0; i < N_AVX; ++i) {
        auto s0 = std::chrono::steady_clock::now();
        st.inference_batch_avx2(in_row.data(), B, out_row.data());
        auto s1 = std::chrono::steady_clock::now();
        lat_batch.push_back(std::chrono::duration<double, std::micro>(s1 - s0).count());
    }
    double ba_mean = std::accumulate(lat_batch.begin(), lat_batch.end(), 0.0) / N_AVX;
    double ba_p50 = median(lat_batch);

    std::cout << std::fixed << std::setprecision(1);
    std::cout << "  [1-sample inference()]      mean=" << sc_mean << " us (" << sc_mean / 1000.0 << " ms) | p50=" << sc_p50 << " us\n";
    std::cout << "  [1-sample inference_u8()]   mean=" << u8_mean << " us (" << u8_mean / 1000.0 << " ms) | p50=" << u8_p50 << " us\n";
    std::cout << "  [32-lane inference_avx2_32] mean=" << ax_mean << " us (" << ax_mean / 32.0 << " us/rec) | p50=" << ax_p50 << " us\n";
    std::cout << "  [32-row  inference_batch]   mean=" << ba_mean << " us (" << ba_mean / 32.0 << " us/rec) | p50=" << ba_p50 << " us\n";
    return mismatches ? 1 : 0;
}
