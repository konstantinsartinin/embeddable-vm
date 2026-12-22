#ifndef EMBEDDABLE_VM_H
#define EMBEDDABLE_VM_H

#include <array>
#include <cstddef>
#include <cstdint>

// Mini VM for remote integrity checks: a server sends a bytecode program, the host process runs it and answers with
// the program's hash plus whatever it EMITs. The server runs the same program over its own copy of the binaries to
// know the expected answer. Programs can only read memory, and every run is step-bounded. With MSVC a bad address
// fails the program; with other compilers reads are unguarded and a bad address crashes the process.
//
// Instructions: one opcode byte (permuted, see kEncode) then operands. Registers are 8 x u64, `a`/`b` are one byte
// each (low 3 bits). rel16 jumps are relative to the end of the jump instruction.
namespace Vm
{
	enum Op : uint8_t
	{
		END,      //                 return hash
		LDI,      // a, imm64        r[a] = imm
		MOV,      // a, b            r[a] = r[b]
		MODBASE,  // a, i8           r[a] = modBases[i], supplied by the host
		TEB,      // a               r[a] = gs:[0x30] (TEB; PEB at +0x60), 0 off x64 MSVC
		RD8,      // a, b            r[a] = *(u8*)r[b]
		RD16,     // a, b
		RD32,     // a, b
		RD64,     // a, b
		ADD,      // a, b            r[a] += r[b]
		SUB,      // a, b
		XOR,      // a, b
		OR,       // a, b
		AND,      // a, b
		MUL,      // a, b
		SHL,      // a, imm8         r[a] <<= imm & 63
		SHR,      // a, imm8
		ROL,      // a, imm8
		MIX,      // a               acc = (acc ^ r[a]) * FNV prime
		DEC,      // a               r[a]--
		JNZ,      // a, rel16        if r[a] != 0: pc += rel
		JZ,       // a, rel16        if r[a] == 0: pc += rel
		JMP,      // rel16
		EMIT,     // a               append r[a] to the reply
		OP_COUNT
	};

	// Change it per release (csharp/Vm.cs must use the same seed). Wire byte = kEncode[op]; every other byte value fails.
	constexpr uint64_t kSeed = 0x756EED80F6225A3Dull;

	// Fisher-Yates over 0..255 driven by splitmix64(kSeed); the server reproduces it to get its encode table.
	constexpr std::array<uint8_t, 256> MakePermutation(uint64_t seed)
	{
		std::array<uint8_t, 256> p{};
		for (int i = 0; i < 256; ++i) p[i] = static_cast<uint8_t>(i);
		for (int i = 255; i > 0; --i)
		{
			seed += 0x9E3779B97F4A7C15ull;
			uint64_t z = seed;
			z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
			z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
			z ^= z >> 31;
			const int j = static_cast<int>(z % static_cast<uint64_t>(i + 1));
			const uint8_t t = p[i]; p[i] = p[j]; p[j] = t;
		}
		return p;
	}
	inline constexpr std::array<uint8_t, 256> kEncode = MakePermutation(kSeed);

	constexpr uint32_t kMaxSteps = 1u << 18;
	constexpr uint32_t kMaxEmit = 1024; // suggested size for `out`

	struct Result
	{
		bool ok;
		uint64_t hash;   // on failure: the pc where it failed
		uint32_t emitted;
	};

	Result Run(const uint8_t* code, size_t len, uint64_t nonce, const uint64_t* modBases, size_t modCount,
		uint64_t* out, uint32_t outCap);
}

#endif // !EMBEDDABLE_VM_H
