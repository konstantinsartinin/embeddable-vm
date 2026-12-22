// Self-test. g++ -std=c++20 vm_test.cpp vm.cpp && ./a.out   |   cl /std:c++20 /EHsc vm_test.cpp vm.cpp && .\vm_test
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
#include "vm.h"

using namespace Vm;

struct Asm
{
	std::vector<uint8_t> b;
	Asm& op(Op o) { b.push_back(kEncode[o]); return *this; }
	Asm& u8(uint8_t v) { b.push_back(v); return *this; }
	Asm& u64(uint64_t v) { for (int i = 0; i < 8; ++i) b.push_back(uint8_t(v >> (8 * i))); return *this; }
	Asm& rel(size_t target) { int16_t r = int16_t(target - (b.size() + 2)); b.push_back(uint8_t(r)); b.push_back(uint8_t(r >> 8)); return *this; }
};

int main()
{
	// permutation: each op has its own wire byte
	for (int i = 0; i < OP_COUNT; ++i)
		for (int j = i + 1; j < OP_COUNT; ++j) assert(kEncode[i] != kEncode[j]);

	// hash COUNT dwords of a buffer with stride 4 and emit the last pointer
	static uint32_t buf[64];
	for (int i = 0; i < 64; ++i) buf[i] = 0x01020304u * (i + 1);
	const uint64_t nonce = 0x1234;
	Asm a;
	a.op(LDI).u8(1).u64(uint64_t(buf)).op(LDI).u8(2).u64(64).op(LDI).u8(3).u64(4);
	size_t loop = a.b.size();
	a.op(RD32).u8(4).u8(1).op(MIX).u8(4).op(ADD).u8(1).u8(3).op(DEC).u8(2).op(JNZ).u8(2).rel(loop);
	a.op(EMIT).u8(1).op(END);

	uint64_t out[kMaxEmit];
	auto r = Run(a.b.data(), a.b.size(), nonce, nullptr, 0, out, kMaxEmit);
	uint64_t want = nonce ^ 0xCBF29CE484222325ull;
	for (auto v : buf) want = (want ^ v) * 0x100000001B3ull;
	assert(r.ok && r.hash == want && r.emitted == 1 && out[0] == uint64_t(buf + 64));

	// infinite loop stops on the step budget
	Asm spin; spin.op(JMP).rel(0);
	assert(!Run(spin.b.data(), spin.b.size(), 0, nullptr, 0, out, kMaxEmit).ok);

	// truncated instruction, unknown byte, bad module index, emit overflow
	Asm trunc; trunc.op(LDI).u8(0).u8(1);
	assert(!Run(trunc.b.data(), trunc.b.size(), 0, nullptr, 0, out, kMaxEmit).ok);
	uint8_t bad = 0; while (true) { bool used = false; for (int i = 0; i < OP_COUNT; ++i) used |= kEncode[i] == bad; if (!used) break; ++bad; }
	assert(!Run(&bad, 1, 0, nullptr, 0, out, kMaxEmit).ok);
	Asm mb; mb.op(MODBASE).u8(0).u8(2).op(END);
	uint64_t bases[2] = { 1, 2 };
	assert(!Run(mb.b.data(), mb.b.size(), 0, bases, 2, out, kMaxEmit).ok);
	Asm em; em.op(EMIT).u8(0).op(EMIT).u8(0).op(END);
	auto e = Run(em.b.data(), em.b.size(), 0, nullptr, 0, out, 1);
	assert(!e.ok && e.emitted == 1 && e.hash == 2); // failed at the second EMIT (pc 2)

	// jump past the end fails instead of reading out of bounds
	Asm far; far.op(JMP).rel(1000);
	assert(!Run(far.b.data(), far.b.size(), 0, nullptr, 0, out, kMaxEmit).ok);

	// ALU + shifts
	Asm alu; alu.op(LDI).u8(0).u64(0x8000000000000001ull).op(ROL).u8(0).u8(1).op(EMIT).u8(0)
		.op(LDI).u8(1).u64(0xF0).op(SHR).u8(1).u8(4).op(EMIT).u8(1).op(END);
	auto x = Run(alu.b.data(), alu.b.size(), 0, nullptr, 0, out, kMaxEmit);
	assert(x.ok && out[0] == 3 && out[1] == 0xF);

#ifdef _MSC_VER
	// a bad address fails the program instead of crashing the process
	Asm av; av.op(RD64).u8(0).u8(1).op(END);
	assert(!Run(av.b.data(), av.b.size(), 0, nullptr, 0, out, kMaxEmit).ok);
#endif

	puts("vm ok");
}
