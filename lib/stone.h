#pragma once
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <string>
#include <unordered_map>
#include <vector>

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

// ABI-stable 32-byte aligned wire storage (identical layout with or without __AVX2__).
struct alignas(32) SimdWire {
    uint8_t bytes[32];
};

struct StoneTestAccess;

class Stone {
    friend struct StoneTestAccess;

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
        // Kept unconditional so sizeof(Stone) and member offsets are invariant across __AVX2__ builds.
        std::vector<uint8_t> wireBuf;
        std::vector<SimdWire> avxWireBuf;
        std::vector<uint8_t> batchIn32;
        std::vector<uint8_t> batchOut32;

        // Constructor-only DFS scratch
        std::vector<uint32_t> nodeToWire;
        void buildFlatIR();

        // Internal backend kernels (dispatched by inference_batch)
        void eval_scalar(const uint8_t* inputs, uint8_t* outputs);
#if defined(__AVX2__)
        void eval_avx2_32(const uint8_t* inputs_32, uint8_t* outputs_32);
#endif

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

        // Arbitrary-batch inference (dispatches to best compile-time backend: AVX2 or scalar):
        // inputs_row_major:  [n_samples * amountOfInputs] bytes (0 or 1)
        // outputs_row_major: [n_samples * amountOfOutputs] bytes (0 or 1)
        void inference_batch(const uint8_t* inputs_row_major, size_t n_samples, uint8_t* outputs_row_major);

        // Diagnostics for benchmarking / cache-footprint inspection
        uint32_t active_gate_count() const;
        uint32_t live_wire_slots() const { return maxLiveSlots; }
        bool uses_u16_slots() const { return useU16Slots; }

        std::string to_verilog();
        std::string emit_verilog(const std::string& path);
};
