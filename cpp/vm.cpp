#include "vm.h"

#include <cstring>

#ifdef _MSC_VER
#include <Windows.h>
#include <intrin.h>
#endif

namespace
{
	constexpr std::array<uint8_t, 256> MakeDecode()
	{
		std::array<uint8_t, 256> d{};
		for (auto& x : d) x = 0xFF; // not an op
		for (int op = 0; op < Vm::OP_COUNT; ++op) d[Vm::kEncode[op]] = static_cast<uint8_t>(op);
		return d;
	}
	constexpr std::array<uint8_t, 256> kDecode = MakeDecode();

	// own function: MSVC refuses __try where C++ objects need unwinding
	bool SafeRead(uint64_t addr, void* dst, size_t n)
	{
#ifdef _MSC_VER
		__try { memcpy(dst, reinterpret_cast<const void*>(addr), n); return true; }
		__except (EXCEPTION_EXECUTE_HANDLER) { return false; }
#else
		// no fault guard without SEH: a bad address crashes the process
		memcpy(dst, reinterpret_cast<const void*>(addr), n);
		return true;
#endif
	}
}

Vm::Result Vm::Run(const uint8_t* code, size_t len, uint64_t nonce, const uint64_t* modBases,
	size_t modCount, uint64_t* out, uint32_t outCap)
{
	uint64_t r[8] = {};
	uint64_t acc = nonce ^ 0xCBF29CE484222325ull;
	uint32_t emitted = 0;
	size_t pc = 0;
	size_t at = 0;

	auto has = [&](size_t n) { return pc <= len && len - pc >= n; };
	auto reg = [&]() -> uint64_t& { return r[code[pc++] & 7]; };
	auto imm16 = [&]() { int16_t v; memcpy(&v, code + pc, 2); pc += 2; return v; };
	auto fail = [&]() { return Result{ false, at, emitted }; };

	for (uint32_t steps = 0; steps < kMaxSteps; ++steps)
	{
		at = pc;
		if (!has(1)) return fail();
		const uint8_t op = kDecode[code[pc++]];
		switch (op)
		{
		case END:
			return { true, acc, emitted };
		case LDI:
		{
			if (!has(9)) return fail();
			auto& a = reg(); memcpy(&a, code + pc, 8); pc += 8; break;
		}
		case MODBASE:
		{
			if (!has(2)) return fail();
			auto& a = reg(); const uint8_t i = code[pc++];
			if (i >= modCount) return fail();
			a = modBases[i]; break;
		}
		case TEB:
		{
			if (!has(1)) return fail();
			auto& a = reg();
#if defined(_MSC_VER) && defined(_M_X64)
			a = __readgsqword(0x30);
#else
			a = 0;
#endif
			break;
		}
		case MIX: case DEC: case EMIT:
		{
			if (!has(1)) return fail();
			auto& a = reg();
			if (op == MIX) acc = (acc ^ a) * 0x100000001B3ull;
			else if (op == DEC) --a;
			else { if (emitted >= outCap) return fail(); out[emitted++] = a; }
			break;
		}
		case SHL: case SHR: case ROL:
		{
			if (!has(2)) return fail();
			auto& a = reg(); const unsigned n = code[pc++] & 63;
			if (op == SHL) a <<= n;
			else if (op == SHR) a >>= n;
			else a = (a << n) | (a >> ((64 - n) & 63));
			break;
		}
		case JNZ: case JZ:
		{
			if (!has(3)) return fail();
			const uint64_t a = reg(); const int16_t rel = imm16();
			if ((a != 0) == (op == JNZ)) pc += rel; // out of range lands in has() next step
			break;
		}
		case JMP:
		{
			if (!has(2)) return fail();
			pc += imm16(); break;
		}
		case MOV: case RD8: case RD16: case RD32: case RD64:
		case ADD: case SUB: case XOR: case OR: case AND: case MUL:
		{
			if (!has(2)) return fail();
			auto& a = reg(); const uint64_t b = reg();
			switch (op)
			{
			case MOV: a = b; break;
			case RD8:  { uint8_t v;  if (!SafeRead(b, &v, 1)) return fail(); a = v; break; }
			case RD16: { uint16_t v; if (!SafeRead(b, &v, 2)) return fail(); a = v; break; }
			case RD32: { uint32_t v; if (!SafeRead(b, &v, 4)) return fail(); a = v; break; }
			case RD64: { uint64_t v; if (!SafeRead(b, &v, 8)) return fail(); a = v; break; }
			case ADD: a += b; break;
			case SUB: a -= b; break;
			case XOR: a ^= b; break;
			case OR:  a |= b; break;
			case AND: a &= b; break;
			case MUL: a *= b; break;
			}
			break;
		}
		default:
			return fail();
		}
	}
	return fail(); // step budget used up
}
