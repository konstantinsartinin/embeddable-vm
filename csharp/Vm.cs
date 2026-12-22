using System.Buffers.Binary;
using System.Numerics;

namespace EmbeddableVm;

// Server half of cpp/vm.h: the same opcodes, seed, limits and failure rules. Keep the two in step.

/// <summary>Opcodes in the order of cpp/vm.h, which documents their operands.</summary>
public enum Op : byte
{
    End, Ldi, Mov, ModBase, Teb, Rd8, Rd16, Rd32, Rd64, Add, Sub, Xor, Or, And, Mul, Shl, Shr, Rol,
    Mix, Dec, Jnz, Jz, Jmp, Emit,
}

/// <param name="Hash">The program's hash, or the offset of the instruction that failed when not <paramref name="Ok"/>.</param>
public sealed record Result(bool Ok, ulong Hash, ulong[] Emitted)
{
    /// <summary>Same outcome, hash and emitted values. The generated == compares the arrays by reference.</summary>
    public bool Matches(Result other) => Ok == other.Ok && Hash == other.Hash && Emitted.AsSpan().SequenceEqual(other.Emitted);
}

/// <summary>Reads <paramref name="size"/> bytes (1, 2, 4 or 8) at an address, or returns null if it is unreadable.</summary>
public delegate ulong? ReadMemory(ulong address, int size);

/// <summary>Reference interpreter: computes what an untampered host answers.</summary>
public static class Vm
{
    public const ulong Seed = 0x756EED80F6225A3D; // = kSeed in cpp/vm.h
    public const int MaxSteps = 1 << 18;
    public const int MaxEmit = 1024;

    internal static readonly byte[] Encode = MakePermutation(Seed);
    private static readonly Op?[] Decode = MakeDecode();

    /// <summary>Memory holding one file image at <paramref name="baseAddress"/> and nothing else.</summary>
    public static ReadMemory Image(ulong baseAddress, byte[] bytes) => (address, size) =>
    {
        ulong offset = unchecked(address - baseAddress);
        if (offset > (ulong)bytes.Length || (ulong)bytes.Length - offset < (ulong)size) return null;
        ulong value = 0;
        for (int i = 0; i < size; i++) value |= (ulong)bytes[(int)offset + i] << (8 * i);
        return value;
    };

    /// <exception cref="NotSupportedException">The program ran TEB, whose value only the host knows.</exception>
    public static Result Run(ReadOnlySpan<byte> code, ulong nonce, ReadOnlySpan<ulong> modBases, ReadMemory read, int outCap = MaxEmit)
    {
        unchecked
        {
            Span<ulong> r = stackalloc ulong[8];
            r.Clear();
            ulong acc = nonce ^ 0xCBF29CE484222325;
            var emitted = new List<ulong>();
            int pc = 0, at = 0;

            Result Fail() => new(false, (ulong)(long)at, [.. emitted]);

            for (int steps = 0; steps < MaxSteps; steps++)
            {
                at = pc;
                if (pc < 0 || pc >= code.Length) return Fail();
                if (Decode[code[pc++]] is not { } op || code.Length - pc < OperandSize(op)) return Fail();
                var args = code.Slice(pc, OperandSize(op));
                pc += args.Length;
                if (op == Op.End) return new(true, acc, [.. emitted]);
                if (op == Op.Jmp) { pc += BinaryPrimitives.ReadInt16LittleEndian(args); continue; }

                ref ulong a = ref r[args[0] & 7];
                switch (op)
                {
                    case Op.Ldi: a = BinaryPrimitives.ReadUInt64LittleEndian(args[1..]); break;
                    case Op.ModBase:
                        if (args[1] >= modBases.Length) return Fail();
                        a = modBases[args[1]];
                        break;
                    case Op.Teb: throw new NotSupportedException("TEB has no reference value");
                    case Op.Mix: acc = (acc ^ a) * 0x100000001B3; break;
                    case Op.Dec: a--; break;
                    case Op.Emit:
                        if (emitted.Count >= outCap) return Fail();
                        emitted.Add(a);
                        break;
                    case Op.Shl: a <<= args[1] & 63; break;
                    case Op.Shr: a >>= args[1] & 63; break;
                    case Op.Rol: a = BitOperations.RotateLeft(a, args[1] & 63); break;
                    case Op.Jnz: if (a != 0) pc += BinaryPrimitives.ReadInt16LittleEndian(args[1..]); break;
                    case Op.Jz: if (a == 0) pc += BinaryPrimitives.ReadInt16LittleEndian(args[1..]); break;
                    default:
                        ulong b = r[args[1] & 7];
                        switch (op)
                        {
                            case Op.Mov: a = b; break;
                            case Op.Rd8 or Op.Rd16 or Op.Rd32 or Op.Rd64:
                                if (read(b, 1 << (op - Op.Rd8)) is not { } value) return Fail();
                                a = value;
                                break;
                            case Op.Add: a += b; break;
                            case Op.Sub: a -= b; break;
                            case Op.Xor: a ^= b; break;
                            case Op.Or: a |= b; break;
                            case Op.And: a &= b; break;
                            case Op.Mul: a *= b; break;
                        }
                        break;
                }
            }
            return Fail(); // step budget used up
        }
    }

    private static int OperandSize(Op op) => op switch
    {
        Op.End => 0,
        Op.Ldi => 9,
        Op.Teb or Op.Mix or Op.Dec or Op.Emit => 1,
        Op.Jnz or Op.Jz => 3,
        _ => 2,
    };

    // Fisher-Yates driven by splitmix64, as MakePermutation in cpp/vm.h
    private static byte[] MakePermutation(ulong seed)
    {
        unchecked
        {
            var p = new byte[256];
            for (int i = 0; i < 256; i++) p[i] = (byte)i;
            for (int i = 255; i > 0; i--)
            {
                seed += 0x9E3779B97F4A7C15;
                ulong z = seed;
                z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9;
                z = (z ^ (z >> 27)) * 0x94D049BB133111EB;
                z ^= z >> 31;
                int j = (int)(z % (ulong)(i + 1));
                (p[i], p[j]) = (p[j], p[i]);
            }
            return p;
        }
    }

    private static Op?[] MakeDecode()
    {
        var d = new Op?[256];
        foreach (var op in Enum.GetValues<Op>()) d[Encode[(int)op]] = op;
        return d;
    }
}

/// <summary>Builds programs. Jumps take label names, resolved by <see cref="Build"/>.</summary>
public sealed class Asm
{
    private readonly List<byte> _code = [];
    private readonly Dictionary<string, int> _labels = [];
    private readonly List<(int At, string Label)> _jumps = [];

    /// <summary>An instruction whose operands are single bytes: everything but LDI and the jumps.</summary>
    public Asm Do(Op op, params ReadOnlySpan<byte> operands)
    {
        _code.Add(Vm.Encode[(int)op]);
        _code.AddRange(operands);
        return this;
    }

    public Asm Ldi(byte a, ulong value)
    {
        Do(Op.Ldi, a);
        for (int i = 0; i < 8; i++) _code.Add((byte)(value >> (8 * i)));
        return this;
    }

    public Asm Label(string name) { _labels.Add(name, _code.Count); return this; }
    public Asm Jmp(string label) => Do(Op.Jmp).Target(label);
    public Asm Jnz(byte a, string label) => Do(Op.Jnz, a).Target(label);
    public Asm Jz(byte a, string label) => Do(Op.Jz, a).Target(label);

    public byte[] Build()
    {
        var code = _code.ToArray();
        foreach (var (at, label) in _jumps)
            BinaryPrimitives.WriteInt16LittleEndian(code.AsSpan(at), checked((short)(_labels[label] - (at + 2))));
        return code;
    }

    private Asm Target(string label)
    {
        _jumps.Add((_code.Count, label));
        _code.AddRange([0, 0]);
        return this;
    }
}
