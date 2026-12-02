#include "utils.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <ios>
#include "stone.h"


Stone::Stone(const std::string& path) {
	std::ifstream file(path, std::ios::binary | std::ios::ate);
	long long size = file.tellg();
	file.seekg(0, std::ios::beg);

	std::vector<char> buffer(static_cast<size_t>(size));
	file.read(buffer.data(), size);
	file.close();

	char* data = buffer.data();
	this->stbHeader = ((StbHeader*)data)[0];

	const uint32_t nIn = this->stbHeader.amountOfInputs;
	const uint32_t K = this->stbHeader.LUTK;
	const uint32_t pebbleSize = (K + 1) * sizeof(uint64_t);
	const uint32_t inputPebbleSize = sizeof(uint64_t);

	const size_t bufferSize = static_cast<size_t>(size) - sizeof(StbHeader);
	this->pebbles = (Pebble*)malloc(bufferSize);
	memcpy(this->pebbles, data + sizeof(StbHeader), bufferSize);

	this->inputs = this->pebbles;
	this->hiddens = (Pebble*)((char*)(this->pebbles) + (static_cast<size_t>(inputPebbleSize) * nIn));

	const uint32_t numHiddens = this->stbHeader.amountOfGates - nIn;
	for (uint32_t i = 0; i < numHiddens; i++) {
		Pebble* currentHidden = (Pebble*)((char*)this->hiddens + static_cast<size_t>(i) * pebbleSize);
		for (uint32_t j = 0; j < K; j++) {
			uint64_t id = (uint64_t)currentHidden->inputs[j];
			if (id < nIn) {
				currentHidden->inputs[j] = &this->inputs[id];
			} else {
				id -= nIn;
				currentHidden->inputs[j] = &this->hiddens[id] + id * K;
			}
		}
	}

	this->outputs = (Pebble*)((char*)this->hiddens + static_cast<size_t>(pebbleSize) * (numHiddens - this->stbHeader.amountOfOutputs));
	this->buildFlatIR();
}

Stone::~Stone() {
	if (this->pebbles) {
		free(this->pebbles);
		this->pebbles = nullptr;
	}
}

uint32_t Stone::active_gate_count() const {
	if (this->stbHeader.LUTK == 6) {
		return this->useU16Slots
			? static_cast<uint32_t>(this->fastGates16.size())
			: static_cast<uint32_t>(this->fastGates32.size());
	}
	return static_cast<uint32_t>(this->flatTT.size());
}

void Stone::buildFlatIR() {
	const uint32_t nIn = this->stbHeader.amountOfInputs;
	const uint32_t nOut = this->stbHeader.amountOfOutputs;
	const uint32_t K = this->stbHeader.LUTK;
	const uint32_t numHiddens = this->stbHeader.amountOfGates - nIn;
	const uint32_t pebbleSize = (K + 1) * sizeof(uint64_t);

	// Wire IDs during topological construction:
	//   [0 .. nIn - 1]     = primary inputs
	//   nIn                = constant 0
	//   nIn + 1            = constant 1
	//   [nIn + 2 .. ...]   = active reachable gates in post-order DFS
	const uint32_t CONST0 = nIn;
	const uint32_t CONST1 = nIn + 1;

	struct RawGate {
		uint64_t tt;
		uint32_t in[6];
	};
	std::vector<RawGate> rawGates;
	rawGates.reserve(numHiddens);

	// Iterative post-order DFS from all outputs (avoids stack overflow on deep DAGs and prunes dead gates)
	std::vector<uint32_t> hiddenWire(numHiddens, UINT32_MAX);
	std::vector<uint8_t> visited(numHiddens, 0);

	auto pebbleToWire = [&](Pebble* p) -> uint32_t {
		if (p < this->hiddens) {
			return static_cast<uint32_t>(p - this->inputs);
		}
		uint32_t hIdx = static_cast<uint32_t>((reinterpret_cast<char*>(p) - reinterpret_cast<char*>(this->hiddens)) / pebbleSize);
		return hiddenWire[hIdx];
	};

	struct Frame {
		uint32_t hIdx;
		uint32_t child;
	};
	std::vector<Frame> dfs;
	dfs.reserve(4096);

	std::vector<uint32_t> rawOutWires(nOut);
	for (uint32_t o = 0; o < nOut; ++o) {
		Pebble* outP = (Pebble*)((char*)this->outputs + static_cast<size_t>(pebbleSize) * o);
		uint32_t rootIdx = static_cast<uint32_t>((reinterpret_cast<char*>(outP) - reinterpret_cast<char*>(this->hiddens)) / pebbleSize);
		if (!visited[rootIdx]) {
			dfs.push_back({rootIdx, 0});
			while (!dfs.empty()) {
				Frame& f = dfs.back();
				Pebble* cur = (Pebble*)((char*)this->hiddens + static_cast<size_t>(f.hIdx) * pebbleSize);
				if (f.child == 0) {
					if (visited[f.hIdx]) {
						dfs.pop_back();
						continue;
					}
					if (cur->tt == 0ULL || cur->tt == ~0ULL) {
						hiddenWire[f.hIdx] = (cur->tt == 0ULL) ? CONST0 : CONST1;
						visited[f.hIdx] = 1;
						dfs.pop_back();
						continue;
					}
				}
				if (f.child < K) {
					Pebble* ch = cur->inputs[f.child++];
					if (ch >= this->hiddens) {
						uint32_t chIdx = static_cast<uint32_t>((reinterpret_cast<char*>(ch) - reinterpret_cast<char*>(this->hiddens)) / pebbleSize);
						if (!visited[chIdx]) {
							dfs.push_back({chIdx, 0});
						}
					}
				} else {
					RawGate rg{};
					rg.tt = cur->tt;
					for (uint32_t k = 0; k < K; ++k) {
						rg.in[k] = pebbleToWire(cur->inputs[k]);
					}
					uint32_t wId = static_cast<uint32_t>(nIn + 2 + rawGates.size());
					rawGates.push_back(rg);
					hiddenWire[f.hIdx] = wId;
					visited[f.hIdx] = 1;
					dfs.pop_back();
				}
			}
		}
		rawOutWires[o] = hiddenWire[rootIdx];
	}

	const uint32_t nActive = static_cast<uint32_t>(rawGates.size());
	const uint32_t totalRawWires = nIn + 2 + nActive;

	// Compute last-use gate index for every wire (liveness analysis)
	std::vector<uint32_t> lastUse(totalRawWires, 0);
	std::vector<uint8_t> isOutputWire(totalRawWires, 0);
	for (uint32_t i = 0; i < nActive; ++i) {
		for (uint32_t k = 0; k < K; ++k) {
			lastUse[rawGates[i].in[k]] = i;
		}
	}
	for (uint32_t o = 0; o < nOut; ++o) {
		isOutputWire[rawOutWires[o]] = 1;
	}

	// Linear-scan LIFO register/slot allocator:
	// Shrinks live wire buffer from O(N_gates) (~475k) down to O(max_cutwidth) (~5k-12k),
	// fitting scalar wires in L1 cache, AVX2 wires in L2 cache, and wire indices in uint16_t!
	std::vector<uint32_t> wireToSlot(totalRawWires, UINT32_MAX);
	for (uint32_t i = 0; i < nIn + 2; ++i) {
		wireToSlot[i] = i;
	}
	uint32_t nextSlot = nIn + 2;
	std::vector<uint32_t> freeSlots;
	freeSlots.reserve(8192);

	std::vector<uint32_t> allocIn(static_cast<size_t>(nActive) * K);
	std::vector<uint32_t> allocOut(nActive);

	for (uint32_t i = 0; i < nActive; ++i) {
		const RawGate& rg = rawGates[i];
		for (uint32_t k = 0; k < K; ++k) {
			allocIn[static_cast<size_t>(i) * K + k] = wireToSlot[rg.in[k]];
		}
		// Release dead input slots (LIFO order keeps recently-written slots hot in L1/L2)
		for (uint32_t k = 0; k < K; ++k) {
			uint32_t w = rg.in[k];
			if (w >= nIn + 2 && !isOutputWire[w] && lastUse[w] == i) {
				// Guard against duplicate pin freeing the same slot twice
				uint32_t s = wireToSlot[w];
				if (s != UINT32_MAX) {
					freeSlots.push_back(s);
					wireToSlot[w] = UINT32_MAX;
				}
			}
		}
		uint32_t outSlot;
		if (!freeSlots.empty()) {
			outSlot = freeSlots.back();
			freeSlots.pop_back();
		} else {
			outSlot = nextSlot++;
		}
		wireToSlot[nIn + 2 + i] = outSlot;
		allocOut[i] = outSlot;
	}

	this->maxLiveSlots = nextSlot;
	this->outputSlots.resize(nOut);
	for (uint32_t o = 0; o < nOut; ++o) {
		this->outputSlots[o] = wireToSlot[rawOutWires[o]];
	}

	if (K == 6) {
		if (this->maxLiveSlots <= 65535) {
			this->useU16Slots = true;
			this->fastGates16.resize(nActive);
			for (uint32_t i = 0; i < nActive; ++i) {
				FastGate6U16& fg = this->fastGates16[i];
				fg.tt = rawGates[i].tt;
				for (uint32_t k = 0; k < 6; ++k) {
					fg.in[k] = static_cast<uint16_t>(allocIn[static_cast<size_t>(i) * 6 + k]);
				}
				fg.out = static_cast<uint16_t>(allocOut[i]);
				fg._pad = 0;
			}
		} else {
			this->useU16Slots = false;
			this->fastGates32.resize(nActive);
			for (uint32_t i = 0; i < nActive; ++i) {
				FastGate6U32& fg = this->fastGates32[i];
				fg.tt = rawGates[i].tt;
				for (uint32_t k = 0; k < 6; ++k) {
					fg.in[k] = allocIn[static_cast<size_t>(i) * 6 + k];
				}
				fg.out = allocOut[i];
			}
		}
	} else {
		this->flatTT.resize(nActive);
		for (uint32_t i = 0; i < nActive; ++i) {
			this->flatTT[i] = rawGates[i].tt;
		}
		this->flatIn = std::move(allocIn);
		this->flatOut = std::move(allocOut);
	}

	// Preallocate zero-malloc inference buffers
	this->wireBuf.assign(this->maxLiveSlots, 0);
	this->outU8Buf.assign(nOut, 0);
#if defined(__AVX2__)
	this->avxWireBuf.resize(this->maxLiveSlots);
#endif
	this->batchIn32.assign(static_cast<size_t>(nIn) * 32, 0);
	this->batchOut32.assign(static_cast<size_t>(nOut) * 32, 0);
}

void Stone::inference_u8(const uint8_t* inputs_u8, uint8_t* outputs_u8) {
	const uint32_t nIn = this->stbHeader.amountOfInputs;
	const uint32_t nOut = this->stbHeader.amountOfOutputs;
	const uint8_t K = this->stbHeader.LUTK;

	uint8_t* __restrict w = this->wireBuf.data();
	if (inputs_u8 != w) {
		for (uint32_t i = 0; i < nIn; ++i) {
			w[i] = inputs_u8[i] & 1U;
		}
	}
	w[nIn] = 0;
	w[nIn + 1] = 1;

	if (K == 6) {
		if (this->useU16Slots) {
			const FastGate6U16* __restrict g = this->fastGates16.data();
			const size_t n = this->fastGates16.size();
			size_t i = 0;
			for (; i + 3 < n; i += 4) {
				{
					const FastGate6U16& gi = g[i];
					const uint32_t idx =
						static_cast<uint32_t>(w[gi.in[0]]) |
						(static_cast<uint32_t>(w[gi.in[1]]) << 1) |
						(static_cast<uint32_t>(w[gi.in[2]]) << 2) |
						(static_cast<uint32_t>(w[gi.in[3]]) << 3) |
						(static_cast<uint32_t>(w[gi.in[4]]) << 4) |
						(static_cast<uint32_t>(w[gi.in[5]]) << 5);
					w[gi.out] = static_cast<uint8_t>((gi.tt >> idx) & 1ULL);
				}
				{
					const FastGate6U16& gi = g[i + 1];
					const uint32_t idx =
						static_cast<uint32_t>(w[gi.in[0]]) |
						(static_cast<uint32_t>(w[gi.in[1]]) << 1) |
						(static_cast<uint32_t>(w[gi.in[2]]) << 2) |
						(static_cast<uint32_t>(w[gi.in[3]]) << 3) |
						(static_cast<uint32_t>(w[gi.in[4]]) << 4) |
						(static_cast<uint32_t>(w[gi.in[5]]) << 5);
					w[gi.out] = static_cast<uint8_t>((gi.tt >> idx) & 1ULL);
				}
				{
					const FastGate6U16& gi = g[i + 2];
					const uint32_t idx =
						static_cast<uint32_t>(w[gi.in[0]]) |
						(static_cast<uint32_t>(w[gi.in[1]]) << 1) |
						(static_cast<uint32_t>(w[gi.in[2]]) << 2) |
						(static_cast<uint32_t>(w[gi.in[3]]) << 3) |
						(static_cast<uint32_t>(w[gi.in[4]]) << 4) |
						(static_cast<uint32_t>(w[gi.in[5]]) << 5);
					w[gi.out] = static_cast<uint8_t>((gi.tt >> idx) & 1ULL);
				}
				{
					const FastGate6U16& gi = g[i + 3];
					const uint32_t idx =
						static_cast<uint32_t>(w[gi.in[0]]) |
						(static_cast<uint32_t>(w[gi.in[1]]) << 1) |
						(static_cast<uint32_t>(w[gi.in[2]]) << 2) |
						(static_cast<uint32_t>(w[gi.in[3]]) << 3) |
						(static_cast<uint32_t>(w[gi.in[4]]) << 4) |
						(static_cast<uint32_t>(w[gi.in[5]]) << 5);
					w[gi.out] = static_cast<uint8_t>((gi.tt >> idx) & 1ULL);
				}
			}
			for (; i < n; ++i) {
				const FastGate6U16& gi = g[i];
				const uint32_t idx =
					static_cast<uint32_t>(w[gi.in[0]]) |
					(static_cast<uint32_t>(w[gi.in[1]]) << 1) |
					(static_cast<uint32_t>(w[gi.in[2]]) << 2) |
					(static_cast<uint32_t>(w[gi.in[3]]) << 3) |
					(static_cast<uint32_t>(w[gi.in[4]]) << 4) |
					(static_cast<uint32_t>(w[gi.in[5]]) << 5);
				w[gi.out] = static_cast<uint8_t>((gi.tt >> idx) & 1ULL);
			}
		} else {
			const FastGate6U32* __restrict g = this->fastGates32.data();
			const size_t n = this->fastGates32.size();
			for (size_t i = 0; i < n; ++i) {
				const FastGate6U32& gi = g[i];
				const uint32_t idx =
					static_cast<uint32_t>(w[gi.in[0]]) |
					(static_cast<uint32_t>(w[gi.in[1]]) << 1) |
					(static_cast<uint32_t>(w[gi.in[2]]) << 2) |
					(static_cast<uint32_t>(w[gi.in[3]]) << 3) |
					(static_cast<uint32_t>(w[gi.in[4]]) << 4) |
					(static_cast<uint32_t>(w[gi.in[5]]) << 5);
				w[gi.out] = static_cast<uint8_t>((gi.tt >> idx) & 1ULL);
			}
		}
	} else {
		const size_t n = this->flatTT.size();
		const uint64_t* __restrict tt = this->flatTT.data();
		const uint32_t* __restrict in = this->flatIn.data();
		const uint32_t* __restrict out = this->flatOut.data();
		for (size_t i = 0; i < n; ++i) {
			uint32_t idx = 0;
			const uint32_t* pins = in + i * K;
			for (uint8_t k = 0; k < K; ++k) {
				idx |= (static_cast<uint32_t>(w[pins[k]]) << k);
			}
			w[out[i]] = static_cast<uint8_t>((tt[i] >> idx) & 1ULL);
		}
	}

	for (uint32_t o = 0; o < nOut; ++o) {
		outputs_u8[o] = w[this->outputSlots[o]];
	}
}

std::vector<bool> Stone::inference(std::vector<bool> &input) {
	const uint32_t nIn = this->stbHeader.amountOfInputs;
	const uint32_t nOut = this->stbHeader.amountOfOutputs;

	uint8_t* __restrict w = this->wireBuf.data();
	for (uint32_t i = 0; i < nIn; ++i) {
		w[i] = input[i] ? 1 : 0;
	}
	this->inference_u8(w, this->outU8Buf.data());

	std::vector<bool> output(nOut);
	for (uint32_t o = 0; o < nOut; ++o) {
		output[o] = (this->outU8Buf[o] != 0);
	}
	return output;
}

void Stone::inference_avx2_32(const uint8_t* inputs_32, uint8_t* outputs_32) {
#if defined(__AVX2__)
	const uint32_t nIn = this->stbHeader.amountOfInputs;
	const uint32_t nOut = this->stbHeader.amountOfOutputs;
	const uint8_t K = this->stbHeader.LUTK;

	__m256i* __restrict w = this->avxWireBuf.data();

	const __m256i ones = _mm256_set1_epi8(1);
	const __m256i bit_lut = _mm256_setr_epi8(
		1, 2, 4, 8, 16, 32, 64, static_cast<char>(128),
		1, 2, 4, 8, 16, 32, 64, static_cast<char>(128),
		1, 2, 4, 8, 16, 32, 64, static_cast<char>(128),
		1, 2, 4, 8, 16, 32, 64, static_cast<char>(128)
	);

	for (uint32_t i = 0; i < nIn; ++i) {
		w[i] = _mm256_and_si256(
			_mm256_loadu_si256(reinterpret_cast<const __m256i*>(inputs_32 + static_cast<size_t>(i) * 32)),
			ones
		);
	}
	w[nIn] = _mm256_setzero_si256();
	w[nIn + 1] = ones;

	if (K == 6) {
		if (this->useU16Slots) {
			const FastGate6U16* __restrict g = this->fastGates16.data();
			const size_t n = this->fastGates16.size();
			size_t i = 0;
			for (; i + 1 < n; i += 2) {
				const FastGate6U16& g0 = g[i];
				w[g0.out] = calcTT6_avx2_32_fast(
					w[g0.in[0]], w[g0.in[1]], w[g0.in[2]],
					w[g0.in[3]], w[g0.in[4]], w[g0.in[5]],
					g0.tt, bit_lut, ones
				);
				const FastGate6U16& g1 = g[i + 1];
				w[g1.out] = calcTT6_avx2_32_fast(
					w[g1.in[0]], w[g1.in[1]], w[g1.in[2]],
					w[g1.in[3]], w[g1.in[4]], w[g1.in[5]],
					g1.tt, bit_lut, ones
				);
			}
			for (; i < n; ++i) {
				const FastGate6U16& gi = g[i];
				w[gi.out] = calcTT6_avx2_32_fast(
					w[gi.in[0]], w[gi.in[1]], w[gi.in[2]],
					w[gi.in[3]], w[gi.in[4]], w[gi.in[5]],
					gi.tt, bit_lut, ones
				);
			}
		} else {
			const FastGate6U32* __restrict g = this->fastGates32.data();
			const size_t n = this->fastGates32.size();
			for (size_t i = 0; i < n; ++i) {
				const FastGate6U32& gi = g[i];
				w[gi.out] = calcTT6_avx2_32_fast(
					w[gi.in[0]], w[gi.in[1]], w[gi.in[2]],
					w[gi.in[3]], w[gi.in[4]], w[gi.in[5]],
					gi.tt, bit_lut, ones
				);
			}
		}
	} else {
		const size_t n = this->flatTT.size();
		const uint64_t* __restrict tt = this->flatTT.data();
		const uint32_t* __restrict in = this->flatIn.data();
		const uint32_t* __restrict out = this->flatOut.data();
		__m256i tmp[6];
		for (size_t i = 0; i < n; ++i) {
			const uint32_t* pins = in + i * K;
			for (uint8_t k = 0; k < K; ++k) {
				tmp[k] = w[pins[k]];
			}
			w[out[i]] = calcTTK_avx2_32(tmp, K, tt[i]);
		}
	}

	for (uint32_t o = 0; o < nOut; ++o) {
		_mm256_storeu_si256(reinterpret_cast<__m256i*>(outputs_32 + static_cast<size_t>(o) * 32), w[this->outputSlots[o]]);
	}
#else
	const uint32_t nIn = this->stbHeader.amountOfInputs;
	const uint32_t nOut = this->stbHeader.amountOfOutputs;
	std::vector<uint8_t> in_u(nIn), out_u(nOut);
	for (uint32_t lane = 0; lane < 32; ++lane) {
		for (uint32_t i = 0; i < nIn; ++i) {
			in_u[i] = inputs_32[static_cast<size_t>(i) * 32 + lane] & 1U;
		}
		this->inference_u8(in_u.data(), out_u.data());
		for (uint32_t o = 0; o < nOut; ++o) {
			outputs_32[static_cast<size_t>(o) * 32 + lane] = out_u[o];
		}
	}
#endif
}

void Stone::inference_batch_avx2(const uint8_t* inputs_row_major, size_t n_samples, uint8_t* outputs_row_major) {
	if (n_samples == 0) return;
	if (n_samples == 1) {
		this->inference_u8(inputs_row_major, outputs_row_major);
		return;
	}

	const uint32_t nIn = this->stbHeader.amountOfInputs;
	const uint32_t nOut = this->stbHeader.amountOfOutputs;
	uint8_t* __restrict in32 = this->batchIn32.data();
	uint8_t* __restrict out32 = this->batchOut32.data();

	for (size_t s0 = 0; s0 < n_samples; s0 += 32) {
		const size_t cnt = (s0 + 32 <= n_samples) ? 32 : (n_samples - s0);
		if (cnt < 32) {
			memset(in32, 0, static_cast<size_t>(nIn) * 32);
		}
		for (size_t lane = 0; lane < cnt; ++lane) {
			const uint8_t* row = inputs_row_major + (s0 + lane) * nIn;
			for (uint32_t i = 0; i < nIn; ++i) {
				in32[static_cast<size_t>(i) * 32 + lane] = row[i] & 1U;
			}
		}
		this->inference_avx2_32(in32, out32);
		for (size_t lane = 0; lane < cnt; ++lane) {
			uint8_t* out_row = outputs_row_major + (s0 + lane) * nOut;
			for (uint32_t o = 0; o < nOut; ++o) {
				out_row[o] = out32[static_cast<size_t>(o) * 32 + lane];
			}
		}
	}
}
