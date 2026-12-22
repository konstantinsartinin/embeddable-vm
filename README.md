# embeddable-vm

A proof-of-concept bytecode VM for remote integrity checks, in two C++20 files with no dependencies. Drop `vm.h` and `vm.cpp` into a project and call one function.

A server sends a small program; the host process runs it and answers with a hash plus any values the program emitted. The server runs the same program over its own copy of the binaries, so it knows what the answer should be. New checks are new bytecode, not a new client build.

## How it works

- **24 instructions, 8 registers of 64 bits.** Loads, ALU ops, shifts, jumps, memory reads, `MIX` (fold a register into the hash) and `EMIT` (append a register to the reply). The full table is in [`vm.h`](vm.h).
- **Read-only.** There is no store instruction and no way to call out.
- **Bounded.** A run stops after 2^18 instructions, and `EMIT` stops at the size of your buffer.
- **Failures are answers.** Truncated code, an unknown byte, a wild jump or (with MSVC) an unreadable address returns `ok = false` and the offset of the instruction that failed.
- **Shuffled opcodes.** `kSeed` permutes the opcode bytes at compile time, so changing it changes the wire format. Both sides need the same seed.
- **Nonce.** It seeds the hash, so an old hash cannot be replayed for a new request.

## Usage

```cpp
#include "vm.h"
#include <cstdio>

int main()
{
	using namespace Vm;

	// r0 = modBases[0]; r1 = first 2 bytes there; hash them, return them
	const uint8_t program[] = {
		kEncode[MODBASE], 0, 0,
		kEncode[RD16], 1, 0,
		kEncode[MIX], 1,
		kEncode[EMIT], 1,
		kEncode[END],
	};

	static const char image[] = "MZ";
	const uint64_t bases[] = { reinterpret_cast<uint64_t>(image) };
	uint64_t out[kMaxEmit];

	const Result r = Run(program, sizeof program, /*nonce*/ 42, bases, 1, out, kMaxEmit);
	std::printf("ok=%d emitted=%u first=%llx\n", r.ok, r.emitted, (unsigned long long)out[0]); // ok=1 emitted=1 first=5a4d
}
```

`vm_test.cpp` has a small assembler (`Asm`) with labels for loops.

## Limits

- **Reads are only fault-safe with MSVC**, which has SEH. Built with GCC or Clang on Linux, a bad address crashes the process.
- **Programs can read anything the process can.** Authenticate where they come from.
- **Little-endian, 64-bit** hosts only.
- **The seed is obfuscation, not a secret.** It ships in the binary, and someone who controls the client can fake the answers. This raises the cost of tampering; it does not prove integrity.
- The transport and the server side are not included.

## Test

```bash
g++ -std=c++20 vm_test.cpp vm.cpp && ./a.out
```

```bat
cl /std:c++20 /EHsc vm_test.cpp vm.cpp && .\vm_test
```

## Licence

MIT
