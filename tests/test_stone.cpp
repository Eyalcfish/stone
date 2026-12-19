#include "test_framework.h"
#include "test_helpers.h"
#include "stone.h"
#include "utils.h"
#include <cstdint>
#include <string>
#include <vector>

struct StoneTestAccess {
	static void eval_scalar(Stone& s, const uint8_t* inputs, uint8_t* outputs) {
		s.eval_scalar(inputs, outputs);
	}
#if defined(__AVX2__)
	static void eval_avx2_32(Stone& s, const uint8_t* inputs_32, uint8_t* outputs_32) {
		s.eval_avx2_32(inputs_32, outputs_32);
	}
#endif
};

static std::vector<uint8_t> evalSingle(Stone& stone, const std::vector<uint8_t>& input) {
	std::vector<uint8_t> output(stone.stbHeader.amountOfOutputs, 0);
	stone.inference_batch(input.data(), 1, output.data());
	return output;
}

TEST_CASE("Stone_StructSizes_And_HeaderValidation") {
	ASSERT_EQ(sizeof(StbHeader), 16);
	ASSERT_EQ(sizeof(Pebble), 8);

	std::string path = "test_header.stb";
	TempFileRemover remover(path);

	StbBuilder builder(4, 2, 2);
	builder.addGate(0x6, {0, 1}); // XOR
	builder.addGate(0x8, {2, 3}); // AND
	builder.writeToTempFile(path);

	Stone stone(path);
	ASSERT_EQ(stone.stbHeader.amountOfInputs, 4);
	ASSERT_EQ(stone.stbHeader.amountOfOutputs, 2);
	ASSERT_EQ(stone.stbHeader.amountOfGates, 6);
	ASSERT_EQ(static_cast<int>(stone.stbHeader.LUTK), 2);
}

TEST_CASE("Stone_SingleGate_AND") {
	std::string path = "test_and.stb";
	TempFileRemover remover(path);

	StbBuilder builder(2, 1, 2);
	builder.addGate(0x8, {0, 1}); // AND
	builder.writeToTempFile(path);

	Stone stone(path);

	for (uint8_t a = 0; a <= 1; ++a) {
		for (uint8_t b = 0; b <= 1; ++b) {
			auto output = evalSingle(stone, {a, b});
			uint8_t expected = (a && b) ? 1 : 0;
			ASSERT_EQ(output[0], expected);
		}
	}
}

TEST_CASE("Stone_SingleGate_OR") {
	std::string path = "test_or.stb";
	TempFileRemover remover(path);

	StbBuilder builder(2, 1, 2);
	builder.addGate(0xE, {0, 1}); // OR
	builder.writeToTempFile(path);

	Stone stone(path);

	for (uint8_t a = 0; a <= 1; ++a) {
		for (uint8_t b = 0; b <= 1; ++b) {
			auto output = evalSingle(stone, {a, b});
			uint8_t expected = (a || b) ? 1 : 0;
			ASSERT_EQ(output[0], expected);
		}
	}
}

TEST_CASE("Stone_SingleGate_XOR") {
	std::string path = "test_xor.stb";
	TempFileRemover remover(path);

	StbBuilder builder(2, 1, 2);
	builder.addGate(0x6, {0, 1}); // XOR
	builder.writeToTempFile(path);

	Stone stone(path);

	for (uint8_t a = 0; a <= 1; ++a) {
		for (uint8_t b = 0; b <= 1; ++b) {
			auto output = evalSingle(stone, {a, b});
			uint8_t expected = (a ^ b);
			ASSERT_EQ(output[0], expected);
		}
	}
}

TEST_CASE("Stone_SingleGate_NAND") {
	std::string path = "test_nand.stb";
	TempFileRemover remover(path);

	StbBuilder builder(2, 1, 2);
	builder.addGate(0x7, {0, 1}); // NAND
	builder.writeToTempFile(path);

	Stone stone(path);

	for (uint8_t a = 0; a <= 1; ++a) {
		for (uint8_t b = 0; b <= 1; ++b) {
			auto output = evalSingle(stone, {a, b});
			uint8_t expected = !(a && b) ? 1 : 0;
			ASSERT_EQ(output[0], expected);
		}
	}
}

TEST_CASE("Stone_MultiOutput_HalfAdder") {
	// Inputs: A (0), B (1)
	// Output 0: Sum = A ^ B (gate 0, id 2)
	// Output 1: Carry = A & B (gate 1, id 3)
	std::string path = "test_half_adder.stb";
	TempFileRemover remover(path);

	StbBuilder builder(2, 2, 2);
	builder.addGate(0x6, {0, 1}); // Gate 0: XOR(A, B) -> Sum
	builder.addGate(0x8, {0, 1}); // Gate 1: AND(A, B) -> Carry
	builder.writeToTempFile(path);

	Stone stone(path);

	for (uint8_t a = 0; a <= 1; ++a) {
		for (uint8_t b = 0; b <= 1; ++b) {
			auto output = evalSingle(stone, {a, b});
			uint8_t expectedSum = a ^ b;
			uint8_t expectedCarry = (a && b) ? 1 : 0;

			ASSERT_EQ(output[0], expectedSum);
			ASSERT_EQ(output[1], expectedCarry);
		}
	}
}

TEST_CASE("Stone_MultiLayer_FullAdder") {
	// Inputs: A (0), B (1), Cin (2)
	// Gate 0 (id 3): P = XOR(A, B)
	// Gate 1 (id 4): G = AND(A, B)
	// Gate 2 (id 5): C1 = AND(P, Cin) -> AND(gate 0, input 2)
	// Gate 3 (id 6): Sum = XOR(P, Cin) -> XOR(gate 0, input 2) -> Output 0
	// Gate 4 (id 7): Cout = OR(G, C1) -> OR(gate 1, gate 2) -> Output 1
	std::string path = "test_full_adder.stb";
	TempFileRemover remover(path);

	StbBuilder builder(3, 2, 2);
	builder.addGate(0x6, {0, 1}); // Gate 0 (id 3): P = A ^ B
	builder.addGate(0x8, {0, 1}); // Gate 1 (id 4): G = A & B
	builder.addGate(0x8, {3, 2}); // Gate 2 (id 5): C1 = P & Cin
	builder.addGate(0x6, {3, 2}); // Gate 3 (id 6): Sum = P ^ Cin (Output 0)
	builder.addGate(0xE, {4, 5}); // Gate 4 (id 7): Cout = G | C1 (Output 1)
	builder.writeToTempFile(path);

	Stone stone(path);

	for (uint8_t a = 0; a <= 1; ++a) {
		for (uint8_t b = 0; b <= 1; ++b) {
			for (uint8_t cin = 0; cin <= 1; ++cin) {
				auto output = evalSingle(stone, {a, b, cin});

				int total = a + b + cin;
				uint8_t expectedSum = (total % 2) != 0 ? 1 : 0;
				uint8_t expectedCout = (total >= 2) ? 1 : 0;

				ASSERT_EQ(output[0], expectedSum);
				ASSERT_EQ(output[1], expectedCout);
			}
		}
	}
}

TEST_CASE("Stone_MultiLayer_ParityChain") {
	// Inputs: A (0), B (1), C (2), D (3)
	// Gate 0 (id 4): XOR(A, B)
	// Gate 1 (id 5): XOR(Gate 0, C) -> XOR(4, 2)
	// Gate 2 (id 6): XOR(Gate 1, D) -> XOR(5, 3) (Output 0)
	std::string path = "test_parity4.stb";
	TempFileRemover remover(path);

	StbBuilder builder(4, 1, 2);
	builder.addGate(0x6, {0, 1}); // Gate 0 (id 4)
	builder.addGate(0x6, {4, 2}); // Gate 1 (id 5)
	builder.addGate(0x6, {5, 3}); // Gate 2 (id 6) -> Output
	builder.writeToTempFile(path);

	Stone stone(path);

	for (uint8_t a = 0; a <= 1; ++a) {
		for (uint8_t b = 0; b <= 1; ++b) {
			for (uint8_t c = 0; c <= 1; ++c) {
				for (uint8_t d = 0; d <= 1; ++d) {
					auto output = evalSingle(stone, {a, b, c, d});
					uint8_t expected = static_cast<uint8_t>(a ^ b ^ c ^ d);
					ASSERT_EQ(output[0], expected);
				}
			}
		}
	}
}

TEST_CASE("Stone_LUT3_Majority") {
	// LUTK = 3
	// 3 inputs (A, B, C), 1 output: Majority-3 gate (tt = 0xE8)
	std::string path = "test_lut3_maj.stb";
	TempFileRemover remover(path);

	StbBuilder builder(3, 1, 3);
	builder.addGate(0xE8, {0, 1, 2}); // Majority-3
	builder.writeToTempFile(path);

	Stone stone(path);
	ASSERT_EQ(static_cast<int>(stone.stbHeader.LUTK), 3);

	for (uint8_t a = 0; a <= 1; ++a) {
		for (uint8_t b = 0; b <= 1; ++b) {
			for (uint8_t c = 0; c <= 1; ++c) {
				auto output = evalSingle(stone, {a, b, c});
				uint8_t expected = (a + b + c >= 2) ? 1 : 0;
				ASSERT_EQ(output[0], expected);
			}
		}
	}
}

TEST_CASE("Stone_LUT4_Parity") {
	// LUTK = 4
	// 4 inputs (0, 1, 2, 3), 1 output: 4-input parity
	uint64_t tt_parity4 = 0;
	for (uint64_t i = 0; i < 16; ++i) {
		int ones = (i & 1) + ((i >> 1) & 1) + ((i >> 2) & 1) + ((i >> 3) & 1);
		if (ones % 2 == 1) {
			tt_parity4 |= (1ULL << i);
		}
	}

	std::string path = "test_lut4_parity.stb";
	TempFileRemover remover(path);

	StbBuilder builder(4, 1, 4);
	builder.addGate(tt_parity4, {0, 1, 2, 3});
	builder.writeToTempFile(path);

	Stone stone(path);
	ASSERT_EQ(static_cast<int>(stone.stbHeader.LUTK), 4);

	for (int i = 0; i < 16; ++i) {
		uint8_t b0 = static_cast<uint8_t>(i & 1);
		uint8_t b1 = static_cast<uint8_t>((i >> 1) & 1);
		uint8_t b2 = static_cast<uint8_t>((i >> 2) & 1);
		uint8_t b3 = static_cast<uint8_t>((i >> 3) & 1);

		auto output = evalSingle(stone, {b0, b1, b2, b3});
		uint8_t expected = static_cast<uint8_t>(b0 ^ b1 ^ b2 ^ b3);
		ASSERT_EQ(output[0], expected);
	}
}

TEST_CASE("Stone_WideCircuitInputs") {
	// 130 inputs, 2 outputs
	// Output 0: XOR of input 0 and input 129
	// Output 1: AND of input 63 and input 64
	std::string path = "test_wide_inputs.stb";
	TempFileRemover remover(path);

	StbBuilder builder(130, 2, 2);
	builder.addGate(0x6, {0, 129}); // Gate 0: XOR(in0, in129) -> Output 0
	builder.addGate(0x8, {63, 64});  // Gate 1: AND(in63, in64) -> Output 1
	builder.writeToTempFile(path);

	Stone stone(path);
	ASSERT_EQ(stone.stbHeader.amountOfInputs, 130);
	ASSERT_EQ(stone.stbHeader.amountOfOutputs, 2);

	std::vector<uint8_t> inputBits(130, 0);
	// Test case 1: all 0
	{
		auto output = evalSingle(stone, inputBits);
		ASSERT_EQ(output[0], 0);
		ASSERT_EQ(output[1], 0);
	}

	// Test case 2: in0 = 1, in129 = 0 => XOR = 1
	{
		inputBits[0] = 1;
		inputBits[129] = 0;
		auto output = evalSingle(stone, inputBits);
		ASSERT_EQ(output[0], 1);
		ASSERT_EQ(output[1], 0);
	}

	// Test case 3: in0 = 1, in129 = 1 => XOR = 0
	{
		inputBits[0] = 1;
		inputBits[129] = 1;
		auto output = evalSingle(stone, inputBits);
		ASSERT_EQ(output[0], 0);
		ASSERT_EQ(output[1], 0);
	}

	// Test case 4: in63 = 1, in64 = 1 => AND = 1
	{
		inputBits[63] = 1;
		inputBits[64] = 1;
		auto output = evalSingle(stone, inputBits);
		ASSERT_EQ(output[1], 1);
	}
}

TEST_CASE("Stone_WideCircuitOutputs") {
	// Circuit with 2 inputs, 130 outputs
	std::string path = "test_wide_outputs.stb";
	TempFileRemover remover(path);

	StbBuilder builder(2, 130, 2);
	for (uint32_t i = 0; i < 130; ++i) {
		if (i % 2 == 0) {
			builder.addGate(0x6, {0, 1});
		} else {
			builder.addGate(0x8, {0, 1});
		}
	}
	builder.writeToTempFile(path);

	Stone stone(path);
	ASSERT_EQ(stone.stbHeader.amountOfOutputs, 130);

	// Test with in0 = 1, in1 = 0
	{
		auto output = evalSingle(stone, {1, 0});
		ASSERT_EQ(output.size(), 130);

		for (uint32_t i = 0; i < 130; ++i) {
			ASSERT_EQ(output[i], (i % 2 == 0) ? 1 : 0);
		}
	}

	// Test with in0 = 1, in1 = 1
	{
		auto output = evalSingle(stone, {1, 1});
		ASSERT_EQ(output.size(), 130);

		for (uint32_t i = 0; i < 130; ++i) {
			ASSERT_EQ(output[i], (i % 2 == 0) ? 0 : 1);
		}
	}
}

TEST_CASE("Stone_Caching_SharedSubexpression") {
	// Diamond DAG with shared subexpression:
	// Gate 0 (id 2): XOR(in0, in1)
	// Gate 1 (id 3): AND(Gate 0, Gate 0)
	// Gate 2 (id 4): OR(Gate 1, Gate 0) (Output 0)
	std::string path = "test_caching_shared.stb";
	TempFileRemover remover(path);

	StbBuilder builder(2, 1, 2);
	builder.addGate(0x6, {0, 1});
	builder.addGate(0x8, {2, 2});
	builder.addGate(0xE, {3, 2});
	builder.writeToTempFile(path);

	Stone stone(path);

	for (uint8_t a = 0; a <= 1; ++a) {
		for (uint8_t b = 0; b <= 1; ++b) {
			auto output = evalSingle(stone, {a, b});

			bool g0 = (a != 0) ^ (b != 0);
			bool g1 = g0 && g0;
			bool g2 = g1 || g0;

			ASSERT_EQ(output[0], g2 ? 1 : 0);
		}
	}
}

TEST_CASE("Stone_Caching_ResetBetweenInferences") {
	// Ensure no stale wire state leaks across subsequent inference_batch() calls
	std::string path = "test_caching_reset.stb";
	TempFileRemover remover(path);

	StbBuilder builder(2, 2, 2);
	builder.addGate(0x6, {0, 1}); // XOR (Sum)
	builder.addGate(0x8, {0, 1}); // AND (Carry)
	builder.writeToTempFile(path);

	Stone stone(path);

	for (int iter = 0; iter < 50; ++iter) {
		{
			auto out1 = evalSingle(stone, {1, 1});
			ASSERT_EQ(out1[0], 0);
			ASSERT_EQ(out1[1], 1);
		}
		{
			auto out2 = evalSingle(stone, {1, 0});
			ASSERT_EQ(out2[0], 1);
			ASSERT_EQ(out2[1], 0);
		}
		{
			auto out3 = evalSingle(stone, {0, 0});
			ASSERT_EQ(out3[0], 0);
			ASSERT_EQ(out3[1], 0);
		}
	}
}

TEST_CASE("Stone_Internal_EvalScalar_LUT6_And_BitMasking") {
	std::string path = "test_internal_scalar_lut6.stb";
	TempFileRemover remover(path);

	// 6 inputs, 2 outputs, LUT-6 with multi-layer shared DAG and arbitrary 64-bit TTs
	StbBuilder builder(6, 2, 6);
	const uint64_t tt0 = 0xDEADBEEFCAFEBABEULL;
	const uint64_t tt1 = 0x123456789ABCDEF0ULL;
	const uint64_t tt2 = 0xF0E1D2C3B4A59687ULL;
	const uint64_t tt3 = 0x55AA33CC0F0FF0F0ULL;
	builder.addGate(tt0, {0, 1, 2, 3, 4, 5}); // id 6
	builder.addGate(tt1, {5, 4, 3, 2, 1, 0}); // id 7
	builder.addGate(tt2, {6, 7, 0, 1, 2, 3}); // id 8 (Output 0)
	builder.addGate(tt3, {7, 6, 5, 4, 3, 2}); // id 9 (Output 1)
	builder.writeToTempFile(path);

	Stone stone(path);

	for (int m = 0; m < 64; ++m) {
		uint8_t in_clean[6];
		uint8_t in_dirty[6];
		for (int b = 0; b < 6; ++b) {
			uint8_t bit = static_cast<uint8_t>((m >> b) & 1);
			in_clean[b] = bit;
			// Upper bits should be masked out (& 1U) by eval_scalar
			in_dirty[b] = static_cast<uint8_t>(bit | 0xFEU);
		}

		// Reference calculation using calcTT directly
		uint8_t rev_m = 0;
		for (int b = 0; b < 6; ++b) {
			rev_m |= static_cast<uint8_t>(((m >> (5 - b)) & 1) << b);
		}
		uint8_t g6 = calcTT(static_cast<uint8_t>(m), tt0) ? 1 : 0;
		uint8_t g7 = calcTT(rev_m, tt1) ? 1 : 0;
		uint8_t idx8 = static_cast<uint8_t>(
			g6 | (g7 << 1) | (in_clean[0] << 2) | (in_clean[1] << 3) | (in_clean[2] << 4) | (in_clean[3] << 5)
		);
		uint8_t idx9 = static_cast<uint8_t>(
			g7 | (g6 << 1) | (in_clean[5] << 2) | (in_clean[4] << 3) | (in_clean[3] << 4) | (in_clean[2] << 5)
		);
		uint8_t exp0 = calcTT(idx8, tt2) ? 1 : 0;
		uint8_t exp1 = calcTT(idx9, tt3) ? 1 : 0;

		uint8_t out_clean[2] = {0, 0};
		uint8_t out_dirty[2] = {0, 0};
		StoneTestAccess::eval_scalar(stone, in_clean, out_clean);
		StoneTestAccess::eval_scalar(stone, in_dirty, out_dirty);

		ASSERT_EQ(out_clean[0], exp0);
		ASSERT_EQ(out_clean[1], exp1);
		ASSERT_EQ(out_dirty[0], exp0);
		ASSERT_EQ(out_dirty[1], exp1);
	}
}

#if defined(__AVX2__)
TEST_CASE("Stone_Internal_EvalAvx2_32_Parity_LUT6_And_LUT3") {
	// 1) LUT-6 multi-layer DAG
	{
		std::string path = "test_internal_avx2_lut6.stb";
		TempFileRemover remover(path);

		StbBuilder builder(6, 2, 6);
		builder.addGate(0xDEADBEEFCAFEBABEULL, {0, 1, 2, 3, 4, 5}); // id 6
		builder.addGate(0x123456789ABCDEF0ULL, {5, 4, 3, 2, 1, 0}); // id 7
		builder.addGate(0xF0E1D2C3B4A59687ULL, {6, 7, 0, 1, 2, 3}); // id 8 (Out 0)
		builder.addGate(0x55AA33CC0F0FF0F0ULL, {7, 6, 5, 4, 3, 2}); // id 9 (Out 1)
		builder.writeToTempFile(path);

		Stone stone(path);

		for (int half = 0; half < 2; ++half) {
			std::vector<uint8_t> in32(6 * 32, 0);
			std::vector<uint8_t> out32(2 * 32, 0);
			for (int lane = 0; lane < 32; ++lane) {
				int m = half * 32 + lane;
				for (int b = 0; b < 6; ++b) {
					in32[b * 32 + lane] = static_cast<uint8_t>((m >> b) & 1);
				}
			}
			StoneTestAccess::eval_avx2_32(stone, in32.data(), out32.data());

			for (int lane = 0; lane < 32; ++lane) {
				int m = half * 32 + lane;
				uint8_t in_s[6];
				uint8_t out_s[2];
				for (int b = 0; b < 6; ++b) in_s[b] = static_cast<uint8_t>((m >> b) & 1);
				StoneTestAccess::eval_scalar(stone, in_s, out_s);
				ASSERT_EQ(out32[0 * 32 + lane], out_s[0]);
				ASSERT_EQ(out32[1 * 32 + lane], out_s[1]);
			}
		}
	}

	// 2) Generic K != 6 (LUT-3) multi-layer DAG
	{
		std::string path = "test_internal_avx2_lut3.stb";
		TempFileRemover remover(path);

		StbBuilder builder(4, 2, 3);
		builder.addGate(0xE8, {0, 1, 2}); // id 4: MAJ(0,1,2)
		builder.addGate(0x96, {1, 2, 3}); // id 5: XOR3(1,2,3)
		builder.addGate(0xCA, {4, 5, 0}); // id 6: MUX(4,5,0) (Out 0)
		builder.addGate(0xE8, {4, 5, 3}); // id 7: MAJ(4,5,3) (Out 1)
		builder.writeToTempFile(path);

		Stone stone(path);

		std::vector<uint8_t> in32(4 * 32, 0);
		std::vector<uint8_t> out32(2 * 32, 0);
		for (int lane = 0; lane < 32; ++lane) {
			int m = lane & 0xF;
			for (int b = 0; b < 4; ++b) {
				in32[b * 32 + lane] = static_cast<uint8_t>((m >> b) & 1);
			}
		}
		StoneTestAccess::eval_avx2_32(stone, in32.data(), out32.data());

		for (int lane = 0; lane < 32; ++lane) {
			int m = lane & 0xF;
			uint8_t in_s[4];
			uint8_t out_s[2];
			for (int b = 0; b < 4; ++b) in_s[b] = static_cast<uint8_t>((m >> b) & 1);
			StoneTestAccess::eval_scalar(stone, in_s, out_s);
			ASSERT_EQ(out32[0 * 32 + lane], out_s[0]);
			ASSERT_EQ(out32[1 * 32 + lane], out_s[1]);
		}
	}
}
#endif

TEST_CASE("Stone_Batch_EdgeLengths_Parity_With_EvalScalar") {
	std::string path = "test_batch_edges_lut6.stb";
	TempFileRemover remover(path);

	StbBuilder builder(6, 2, 6);
	builder.addGate(0xDEADBEEFCAFEBABEULL, {0, 1, 2, 3, 4, 5}); // id 6
	builder.addGate(0x123456789ABCDEF0ULL, {5, 4, 3, 2, 1, 0}); // id 7
	builder.addGate(0xF0E1D2C3B4A59687ULL, {6, 7, 0, 1, 2, 3}); // id 8 (Output 0)
	builder.addGate(0x55AA33CC0F0FF0F0ULL, {7, 6, 5, 4, 3, 2}); // id 9 (Output 1)
	builder.writeToTempFile(path);

	Stone stone(path);

	// Zero-length call should be a safe no-op
	{
		uint8_t sentinel[2] = {0x5A, 0xA5};
		stone.inference_batch(nullptr, 0, sentinel);
		ASSERT_EQ(sentinel[0], 0x5A);
		ASSERT_EQ(sentinel[1], 0xA5);
	}

	const size_t lengths[] = {1, 2, 31, 32, 33, 64, 65};
	for (size_t n : lengths) {
		std::vector<uint8_t> in_batch(n * 6);
		std::vector<uint8_t> out_batch(n * 2, 0xFF);
		for (size_t s = 0; s < n; ++s) {
			uint8_t m = static_cast<uint8_t>((s * 13 + 7) & 63);
			for (int b = 0; b < 6; ++b) {
				in_batch[s * 6 + b] = static_cast<uint8_t>(((m >> b) & 1) | ((s & 1) ? 0xFEU : 0U));
			}
		}

		stone.inference_batch(in_batch.data(), n, out_batch.data());

		for (size_t s = 0; s < n; ++s) {
			uint8_t ref[2] = {0, 0};
			StoneTestAccess::eval_scalar(stone, in_batch.data() + s * 6, ref);
			ASSERT_EQ(out_batch[s * 2 + 0], ref[0]);
			ASSERT_EQ(out_batch[s * 2 + 1], ref[1]);
		}
	}
}

TEST_CASE("Stone_Batch_LUT3_And_ConstantGates_Analytical") {
	// Tests K != 6 (LUT-3) + constant-0 (tt=0) and constant-1 (tt=~0ULL) gates across
	// eval_scalar, eval_avx2_32 (when __AVX2__), and inference_batch edge lengths.
	std::string path = "test_batch_lut3_const.stb";
	TempFileRemover remover(path);

	StbBuilder builder(4, 3, 3);
	builder.addGate(0ULL, {0, 1, 2});    // id 4: CONST0
	builder.addGate(~0ULL, {0, 1, 2});   // id 5: CONST1
	builder.addGate(0xE8, {0, 1, 2});    // id 6: MAJ(0,1,2)
	builder.addGate(0x96, {6, 5, 3});    // id 7: XOR3(MAJ, 1, in3) (Out 0)
	builder.addGate(0xCA, {4, 6, 3});    // id 8: MUX(0, MAJ, in3) = in3 ? MAJ : 0 (Out 1)
	builder.addGate(~0ULL, {0, 1, 2});   // id 9: direct CONST1 output (Out 2)
	builder.writeToTempFile(path);

	Stone stone(path);

	auto analytical = [](uint8_t i0, uint8_t i1, uint8_t i2, uint8_t i3, uint8_t out[3]) {
		uint8_t maj = (i0 + i1 + i2 >= 2) ? 1 : 0;
		out[0] = static_cast<uint8_t>(maj ^ 1 ^ i3);
		out[1] = i3 ? maj : 0;
		out[2] = 1;
	};

	const size_t lengths[] = {1, 2, 31, 32, 33, 64, 65};
	for (size_t n : lengths) {
		std::vector<uint8_t> in_batch(n * 4);
		std::vector<uint8_t> out_batch(n * 3, 0xFF);
		for (size_t s = 0; s < n; ++s) {
			uint8_t m = static_cast<uint8_t>(s & 0xF);
			for (int b = 0; b < 4; ++b) {
				in_batch[s * 4 + b] = static_cast<uint8_t>(((m >> b) & 1) | 0xFEU);
			}
		}
		stone.inference_batch(in_batch.data(), n, out_batch.data());

		for (size_t s = 0; s < n; ++s) {
			uint8_t m = static_cast<uint8_t>(s & 0xF);
			uint8_t exp[3];
			analytical(m & 1, (m >> 1) & 1, (m >> 2) & 1, (m >> 3) & 1, exp);
			uint8_t sc[3] = {0, 0, 0};
			StoneTestAccess::eval_scalar(stone, in_batch.data() + s * 4, sc);
			for (int o = 0; o < 3; ++o) {
				ASSERT_EQ(sc[o], exp[o]);
				ASSERT_EQ(out_batch[s * 3 + o], exp[o]);
			}
		}
	}
}

extern "C" {
	void* stone_create(const char* path);
	void stone_destroy(void* handle);
	uint32_t stone_num_inputs(void* handle);
	uint32_t stone_num_outputs(void* handle);
	uint32_t stone_active_gates(void* handle);
	uint32_t stone_live_slots(void* handle);
	void stone_eval_batch(void* handle, const uint8_t* in_row, size_t n_samples, uint8_t* out_row);
}

TEST_CASE("Stone_C_API_Lifecycle_And_EvalBatch") {
	std::string path = "test_c_api.stb";
	TempFileRemover remover(path);

	StbBuilder builder(2, 2, 2);
	builder.addGate(0x6, {0, 1}); // XOR
	builder.addGate(0x8, {0, 1}); // AND
	builder.writeToTempFile(path);

	void* h = stone_create(path.c_str());
	ASSERT_TRUE(h != nullptr);
	ASSERT_EQ(stone_num_inputs(h), 2);
	ASSERT_EQ(stone_num_outputs(h), 2);
	ASSERT_EQ(stone_active_gates(h), 2);
	ASSERT_TRUE(stone_live_slots(h) >= 4);

	// 0-sample no-op
	uint8_t sentinel[2] = {0x5A, 0xA5};
	stone_eval_batch(h, nullptr, 0, sentinel);
	ASSERT_EQ(sentinel[0], 0x5A);
	ASSERT_EQ(sentinel[1], 0xA5);

	// 35 samples (> 32 to exercise AVX2 chunk + tail, and scalar loop)
	const size_t N = 35;
	std::vector<uint8_t> in(N * 2);
	std::vector<uint8_t> out(N * 2, 0xFF);
	for (size_t s = 0; s < N; ++s) {
		in[s * 2 + 0] = static_cast<uint8_t>(s & 1);
		in[s * 2 + 1] = static_cast<uint8_t>((s >> 1) & 1);
	}
	stone_eval_batch(h, in.data(), N, out.data());

	for (size_t s = 0; s < N; ++s) {
		uint8_t a = in[s * 2 + 0];
		uint8_t b = in[s * 2 + 1];
		ASSERT_EQ(out[s * 2 + 0], static_cast<uint8_t>(a ^ b));
		ASSERT_EQ(out[s * 2 + 1], static_cast<uint8_t>(a & b));
	}

	stone_destroy(h);
}
