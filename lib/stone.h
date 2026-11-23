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


class Stone {
    private:
         std::vector<uint64_t> lutStack;
         std::vector<uint8_t> cacheStack;
         uint32_t cacheStackPointer;
         std::vector<uint8_t> valueStack;
         uint32_t valueStackPointer;

#if defined(__AVX2__)
         std::vector<__m256i> avxCacheStack;
         std::vector<__m256i> avxValueStack;
#endif
         size_t maxCacheStackSize{0};
         size_t maxValueStackDepth{0};

        bool pebbleProcess(Pebble* self);
        std::vector<bool> initInference();

    public:
        Pebble* inputs;
        Pebble* hiddens;
        Pebble* outputs;
        Pebble* pebbles;

        std::unordered_map<uint64_t, uint64_t> cacheTransMap;

        std::vector<uint8_t> cache; // 00 -> not cached ; 10 -> cached 0 ; 11 -> cached 1
        std::vector<uint8_t> value;

        StbHeader stbHeader;

        Stone(const std::string& path);

        std::vector<bool> inference(std::vector<bool> &input);

        // AVX2 32-lane parallel inference:
        // inputs_32:  [amountOfInputs * 32] bytes (0x00 or 0x01 per lane)
        // outputs_32: [amountOfOutputs * 32] bytes (0x00 or 0x01 per lane)
        void inference_avx2_32(const uint8_t* inputs_32, uint8_t* outputs_32);

        // Arbitrary-batch AVX2 inference (n_samples parallel evaluations):
        // inputs_row_major:  [n_samples * amountOfInputs] bytes (0 or 1)
        // outputs_row_major: [n_samples * amountOfOutputs] bytes (0 or 1)
        void inference_batch_avx2(const uint8_t* inputs_row_major, size_t n_samples, uint8_t* outputs_row_major);

        std::string to_verilog();

        std::string emit_verilog(const std::string& path);
};
