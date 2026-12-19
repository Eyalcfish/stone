#include "stone.h"
#include <cstddef>
#include <cstdint>

extern "C" {

#ifdef _WIN32
#define STONE_API __declspec(dllexport)
#else
#define STONE_API __attribute__((visibility("default")))
#endif

STONE_API void* stone_create(const char* path) {
    return new Stone(path);
}

STONE_API void stone_destroy(void* handle) {
    delete static_cast<Stone*>(handle);
}

STONE_API uint32_t stone_num_inputs(void* handle) {
    return static_cast<Stone*>(handle)->stbHeader.amountOfInputs;
}

STONE_API uint32_t stone_num_outputs(void* handle) {
    return static_cast<Stone*>(handle)->stbHeader.amountOfOutputs;
}

STONE_API uint32_t stone_active_gates(void* handle) {
    return static_cast<Stone*>(handle)->active_gate_count();
}

STONE_API uint32_t stone_live_slots(void* handle) {
    return static_cast<Stone*>(handle)->live_wire_slots();
}

STONE_API void stone_eval_batch(void* handle, const uint8_t* in_row, size_t n_samples, uint8_t* out_row) {
    static_cast<Stone*>(handle)->inference_batch(in_row, n_samples, out_row);
}

} // extern "C"
