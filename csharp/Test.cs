// Plays the server against cpp/host.cpp: an integrity check on a clean and a patched image, then random programs
// through both interpreters. Usage: dotnet run --project csharp -- <path to host>
using System.Diagnostics;
using System.Globalization;
using EmbeddableVm;

if (args.Length != 1) { Console.Error.WriteLine("usage: dotnet run --project csharp -- <path to host>"); return 2; }

var rng = new Random(1);
var clean = new byte[4096];
rng.NextBytes(clean);
var patched = (byte[])clean.Clone();
patched[1234] ^= 1;

// hash the image 4 bytes at a time
var check = new Asm()
    .Do(Op.ModBase, 0, 0)
    .Ldi(1, (ulong)clean.Length / 4)
    .Ldi(2, 4)
    .Label("next")
    .Do(Op.Rd32, 3, 0)
    .Do(Op.Mix, 3)
    .Do(Op.Add, 0, 2)
    .Do(Op.Dec, 1)
    .Jnz(1, "next")
    .Do(Op.End)
    .Build();

const ulong nonce = 0x1234;
// the server does not know where the client loaded the image; this program's answer does not depend on it
var expected = Vm.Run(check, nonce, [0x140000000], Vm.Image(0x140000000, clean));
Check(expected.Ok, "reference run");

using (var host = new Host(args[0], patched))
    Check(!host.Run(check, nonce).Matches(expected), "patched image is caught");

using (var host = new Host(args[0], clean))
{
    Check(host.Run(check, nonce).Matches(expected), "clean image passes");

    int compared = 0, ok = 0, budget = 0;
    var spin = new Asm().Ldi(0, 1).Label("x").Do(Op.Mix, 0).Jmp("x").Build();
    Compare(spin, Vm.MaxEmit);
    for (int i = 0; i < 20_000; i++) Compare(RandomProgram(), rng.Next(6));
    Console.WriteLine($"ok: {compared} programs agree ({ok} finished, {compared - ok} failed the same way)");
    Check(ok > 1000 && compared - ok > 1000 && budget > 0, "fuzzing reached success, failure and the step budget");

    void Compare(byte[] code, int outCap)
    {
        // a read outside the image has no reference value, and crashes a host without SEH: skip those programs
        bool outside = false;
        var image = Vm.Image(host.Base, clean);
        ulong? Read(ulong address, int size) { var v = image(address, size); outside |= v is null; return v; }

        Result want;
        try { want = Vm.Run(code, nonce, [host.Base], Read, outCap); }
        catch (NotSupportedException) { return; }
        if (outside) return;

        var got = host.Run(code, nonce, outCap);
        if (!got.Matches(want)) throw new Exception($"mismatch on {Convert.ToHexString(code)}: C# {want}, C++ {got}");
        compared++;
        if (want.Ok) ok++;
        else if (code == spin) budget++;
    }
}
return 0;

byte[] RandomProgram()
{
    var asm = new Asm();
    byte Reg() => (byte)rng.Next(8);
    int count = rng.Next(1, 24);
    for (int i = 0; i < count; i++)
    {
        asm.Label($"{i}");
        var op = (Op)rng.Next(1, 24);
        switch (op)
        {
            case Op.Teb: break;
            case Op.Ldi: asm.Ldi(Reg(), (ulong)rng.NextInt64(long.MinValue, long.MaxValue) >> rng.Next(64)); break;
            case Op.ModBase: asm.Do(op, Reg(), (byte)(rng.Next(20) == 0 ? 1 : 0)); break;
            case Op.Rd8 or Op.Rd16 or Op.Rd32 or Op.Rd64: // base + offset, so most reads hit the image
                byte p = Reg(), q = (byte)((p + 1) & 7);
                asm.Do(Op.ModBase, p, 0).Ldi(q, (ulong)rng.Next(clean.Length - 7)).Do(Op.Add, p, q).Do(op, Reg(), p);
                break;
            case Op.Mix or Op.Dec or Op.Emit: asm.Do(op, Reg()); break;
            case Op.Jmp: asm.Jmp($"{rng.Next(i, count)}"); break; // mostly forward: few programs need the whole step budget
            case Op.Jnz: asm.Jnz(Reg(), $"{rng.Next(i + 1, count + 1)}"); break;
            case Op.Jz: asm.Jz(Reg(), $"{rng.Next(i + 1, count + 1)}"); break;
            default: asm.Do(op, Reg(), (byte)rng.Next(256)); break;
        }
    }
    var code = asm.Label($"{count}").Do(Op.End).Build();
    // damage some: wild jumps, unknown bytes, truncation
    if (rng.Next(3) == 0) code[rng.Next(code.Length)] = (byte)rng.Next(256);
    if (rng.Next(6) == 0) code = code[..rng.Next(1, code.Length + 1)];
    return code;
}

static void Check(bool condition, string what)
{
    if (!condition) throw new Exception("FAILED: " + what);
    Console.WriteLine("ok: " + what);
}

sealed class Host : IDisposable
{
    private readonly string _image = Path.GetTempFileName();
    private readonly Process _process;
    public ulong Base { get; }

    public Host(string path, byte[] image)
    {
        File.WriteAllBytes(_image, image);
        _process = Process.Start(new ProcessStartInfo(Path.GetFullPath(path), [_image])
        {
            RedirectStandardInput = true,
            RedirectStandardOutput = true,
        })!;
        Base = Hex(ReadLine());
    }

    public Result Run(byte[] code, ulong nonce, int outCap = Vm.MaxEmit)
    {
        _process.StandardInput.WriteLine($"{nonce:x} {outCap:x} {Convert.ToHexString(code)}");
        var reply = ReadLine().Split(' ');
        return new(reply[0] == "1", Hex(reply[1]), [.. reply[2..].Select(Hex)]);
    }

    public void Dispose()
    {
        _process.StandardInput.Close();
        _process.WaitForExit();
        _process.Dispose();
        File.Delete(_image);
    }

    private string ReadLine() => _process.StandardOutput.ReadLine() ?? throw new Exception("host exited");
    private static ulong Hex(string s) => ulong.Parse(s, NumberStyles.HexNumber);
}
