![embeddable-vm — bytecode VM for remote integrity checks](docs/hero.svg)

A small bytecode VM for remote integrity checks: the server sends a program, the client runs it over its own memory and answers with a hash. The client half is **two C++20 files** you drop into a project; the server half is **one C# file** with an assembler and a matching interpreter. Zero dependencies.

- **New check, same client:** a check is bytecode, so adding one doesn't mean shipping a build.
- **Look, don't touch:** there is no store instruction and no way to call out. Every run stops after 2^18 instructions.
- **Two interpreters, one answer:** about 19,000 random programs go through both the C++ and the C#, and every hash, value, and failure has to match.

It's a proof of concept: the transport is yours to bring.

> **Writeup:** [My two interpreters agreed on everything except how to fail](https://sartin.in/posts/two-interpreters.html)

## How it works

![Server and client round trip](docs/flow.svg)

- **The server knows the answer first:** it runs the same program over a clean copy of the binary, then compares.
- **Nonce:** seeds the hash, so yesterday's answer is no use today.
- **Shuffled opcodes:** a compile-time seed permutes the opcode bytes. Change it in `cpp/vm.h` and `csharp/Vm.cs` together, and old bytecode stops making sense.
- **Failures are answers too:** truncated code, an unknown byte, or a wild jump returns `ok = false` and the offset of the instruction that failed.

## Usage

**Server (C#):** build a program that hashes the image 4 bytes at a time, and work out the right answer.

```csharp
using EmbeddableVm;

byte[] program = new Asm()
    .Do(Op.ModBase, 0, 0)              // r0 = image base
    .Ldi(1, (ulong)image.Length / 4)   // r1 = words left
    .Ldi(2, 4)
    .Label("next")
    .Do(Op.Rd32, 3, 0)                 // r3 = *r0
    .Do(Op.Mix, 3)                     // fold r3 into the hash
    .Do(Op.Add, 0, 2)
    .Do(Op.Dec, 1)
    .Jnz(1, "next")
    .Do(Op.End)
    .Build();

const ulong Base = 0x140000000; // any address: this program never hashes a pointer
Result expected = Vm.Run(program, nonce, [Base], Vm.Image(Base, image));
```

**Client (C++):** run whatever arrives and send the result back.

```cpp
#include "vm.h"

const uint64_t bases[] = { imageBase };
uint64_t out[Vm::kMaxEmit];

const Vm::Result r = Vm::Run(program, size, nonce, bases, 1, out, Vm::kMaxEmit);
// reply with r.ok, r.hash and the first r.emitted values of out
```

Then `answer.Matches(expected)` on the server settles it.

`image` has to be the bytes as they sit in **memory**. A loader maps sections and applies relocations, so for a real executable either lay the file out the same way or stick to ranges the loader leaves alone.

## Instructions

8 registers of 64 bits, one hash accumulator.

| Instructions | What they do |
|---|---|
| `LDI` `MOV` | Load a constant, copy a register |
| `MODBASE` | Base address of a module, from the list the client passes in |
| `TEB` | Windows thread block, for walking the loader's module list (0 without x64 MSVC) |
| `RD8` `RD16` `RD32` `RD64` | Read memory |
| `ADD` `SUB` `MUL` `XOR` `OR` `AND` `SHL` `SHR` `ROL` `DEC` | Arithmetic |
| `JMP` `JZ` `JNZ` | Relative jumps |
| `MIX` | Fold a register into the hash |
| `EMIT` | Append a register to the answer |
| `END` | Finish and return the hash |

Operands and encoding are in [`cpp/vm.h`](cpp/vm.h).

## Limits

- **It raises the cost of tampering; it doesn't prove integrity.** The seed ships in the client, and whoever controls the client can fake the answers.
- **Bad reads are only caught with MSVC**, through SEH. With GCC or Clang, a bad address crashes the process.
- **Programs can read anything the process can.** Authenticate the server that sends them.
- **`TEB` has no reference value:** the C# interpreter throws on it, so check those answers by hand.
- **Little-endian, 64-bit** clients only.

## Tests

Needs a C++20 compiler and the .NET 10 SDK.

```bash
g++ -std=c++20 cpp/vm_test.cpp cpp/vm.cpp && ./a.out
g++ -std=c++20 -O2 cpp/host.cpp cpp/vm.cpp -o host
dotnet run --project csharp -- ./host
```

With MSVC, from a developer prompt:

```bat
cl /std:c++20 /EHsc cpp\vm_test.cpp cpp\vm.cpp && .\vm_test
cl /std:c++20 /EHsc cpp\host.cpp cpp\vm.cpp
dotnet run --project csharp -- .\host.exe
```

The last command plays the server against a real C++ process: a clean image passes, one flipped bit is caught, then the random programs run.

## Licence

MIT
