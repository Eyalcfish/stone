#pragma once
#include <iostream>
#include <unordered_map>
#include <vector>
#include <cstdint>
#include <immintrin.h>

typedef struct StbHeader { // This struct must be 16 bytes packed(4,4,4,4)
    uint32_t amountOfInputs;
    uint32_t amountOfOutputs;
    uint32_t amountOfGates;
    uint8_t LUTK;
} StbHeader;

typedef struct Pebble {
    uint64_t tt;
    Pebble* inputs[]; // Inputs must be below tt
} Pebble;

// Compact 24-byte aligned zero-branch LUT-6 gate using uint16_t liveness-allocated wire slots.
struct alignas(8) FastGate6U16 {
    uint64_t tt;
    uint16_t in[6];
    uint16_t out;
    uint16_t _pad;
};

// Fallback 36-byte zero-branch LUT-6 gate when peak live wires > 65535.
struct alignas(8) FastGate6U32 {
    uint64_t tt;
    uint32_t in[6];
    uint32_t out;
};

class Stone {
    private:
        // Legacy/generic K!=6 flat IR (still zero-branch!)
        std::vector<uint64_t> flatTT;
        std::vector<uint32_t> flatIn;
        std::vector<uint32_t> flatOut;

        // Ultra-fast K==6 flat IR with liveness-recycled wire slots
        std::vector<FastGate6U16> fastGates16;
        std::vector<FastGate6U32> fastGates32;
        std::vector<uint32_t> outputSlots;
        uint32_t maxLiveSlots{0};
        bool useU16Slots{false};

        // Preallocated zero-malloc execution buffers (L1-resident for scalar, L2-resident for AVX2)
        std::vector<uint8_t> wireBuf;
        std::vector<uint8_t> outU8Buf;
#if defined(__AVX2__)
        std::vector<__m256i> avxWireBuf;
#endif
        std::vector<uint8_t> batchIn32;
        std::vector<uint8_t> batchOut32;

        // Constructor-only DFS scratch
        std::vector<uint32_t> nodeToWire;
        void buildFlatIR();

    public:
        Pebble* inputs;
        Pebble* hiddens;
        Pebble* outputs;
        Pebble* pebbles;

        std::vector<uint8_t> cache;
        std::vector<uint8_t> value;

        StbHeader stbHeader;

        Stone(const std::string& path);
        ~Stone();

        // Single-sample inference (std::vector<bool> API)
        std::vector<bool> inference(std::vector<bool> &input);

        // Zero-allocation single-sample inference (0/1 uint8_t arrays)
        void inference_u8(const uint8_t* inputs_u8, uint8_t* outputs_u8);

        // AVX2 32-lane parallel inference:
        // inputs_32:  [amountOfInputs * 32] bytes (0x00 or 0x01 per lane)
        // outputs_32: [amountOfOutputs * 32] bytes (0x00 or 0x01 per lane)
        void inference_avx2_32(const uint8_t* inputs_32, uint8_t* outputs_32);

        // Arbitrary-batch AVX2 inference (n_samples parallel evaluations):
        // inputs_row_major:  [n_samples * amountOfInputs] bytes (0 or 1)
        // outputs_row_major: [n_samples * amountOfOutputs] bytes (0 or 1)
        void inference_batch_avx2(const uint8_t* inputs_row_major, size_t n_samples, uint8_t* outputs_row_major);

        // Diagnostics for benchmarking / cache-footprint inspection
        uint32_t active_gate_count() const;
        uint32_t live_wire_slots() const { return maxLiveSlots; }
        bool uses_u16_slots() const { return useU16Slots; }

        std::string to_verilog();
        std::string emit_verilog(const std::string& path);
};
