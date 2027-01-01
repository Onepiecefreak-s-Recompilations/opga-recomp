using System.Buffers.Binary;
using System.Collections.Concurrent;
using Translator.Core.Analysis.Ssa;
using Translator.Core.Ir;
using Translator.Core.Loading;
using Translator.Core.Translation;

namespace Translator.Core.Tables;

/// <summary>
/// The guest code <c>check-tables</c> reads: the program image, its executable ranges, the function starts of
/// <c>MAP.txt</c> and the SDA bases (<c>recomp.yml</c> <c>sda_base</c> / <c>sda2_base</c>, r13 / r2).
/// </summary>
public sealed class GuestCode
{
    private readonly uint[] _starts;

    public GuestCode(ProgramImage image, IReadOnlyList<AddressRange> text, IEnumerable<uint> functionStarts, uint sdaBase,
        uint sda2Base, IReadOnlyDictionary<uint, string>? names = null)
    {
        Image = image;
        Text = text;
        _starts = functionStarts.Distinct().Order().ToArray();
        SdaBase = sdaBase;
        Sda2Base = sda2Base;
        Names = names ?? new Dictionary<uint, string>();
    }

    public ProgramImage Image { get; }
    public IReadOnlyList<AddressRange> Text { get; }
    public IReadOnlyList<uint> FunctionStarts => _starts;
    public uint SdaBase { get; }
    public uint Sda2Base { get; }
    public IReadOnlyDictionary<uint, string> Names { get; }

    public static GuestCode FromMap(ProgramImage image, IReadOnlyList<AddressRange> text, FunctionMap map, uint sdaBase, uint sda2Base)
    {
        var names = new Dictionary<uint, string>();
        foreach (var address in map.Addresses)
        {
            if (map.NameOf(address) is { } name)
                names[address] = name;
        }
        return new GuestCode(image, text, map.Addresses, sdaBase, sda2Base, names);
    }

    public bool IsText(uint address) => address % 4 == 0 && Text.Any(range => range.Contains(address));

    public bool IsFunctionStart(uint address) => Array.BinarySearch(_starts, address) >= 0;

    public bool TryReadWord(uint address, out uint word)
    {
        word = 0;
        if (!Image.Contains(address, 4))
            return false;
        word = BinaryPrimitives.ReadUInt32BigEndian(Image.Memory.AsSpan(Image.GetOffset(address, 4), 4));
        return true;
    }

    public uint ReadWord(uint address) =>
        TryReadWord(address, out var word) ? word : throw new ArgumentOutOfRangeException(nameof(address), $"0x{address:X8} is outside the image");

    /// <summary>
    /// The start of the <c>MAP.txt</c> function that holds the instruction at <paramref name="address"/>: the last start
    /// at or below it, within the same executable range; null when the address is not code of a mapped function.
    /// </summary>
    public uint? FunctionOf(uint address)
    {
        if (!IsText(address))
            return null;
        var index = Array.BinarySearch(_starts, address);
        if (index < 0)
            index = ~index - 1;
        if (index < 0)
            return null;
        var start = _starts[index];
        var range = Text.First(range => range.Contains(address));
        return range.Contains(start) ? start : null;
    }

    /// <summary>The half-open range of the function that starts at <paramref name="start"/>: up to the next start or the end of its code.</summary>
    public AddressRange FunctionRange(uint start)
    {
        var index = Array.BinarySearch(_starts, start);
        var text = Text.First(range => range.Contains(start));
        var end = index >= 0 && index + 1 < _starts.Length && _starts[index + 1] <= text.End ? _starts[index + 1] : text.End;
        return new AddressRange(start, end);
    }

    public string Describe(uint function) =>
        Names.TryGetValue(function, out var name) ? $"{name} {function:X8}" : $"{function:X8}";
}

public enum GuestFoldKind
{
    /// <summary>A register result: <c>addi</c> / <c>subi</c> / <c>addic</c> / <c>ori</c> / <c>addis</c> / <c>add</c> of known operands.</summary>
    Value,
    /// <summary>The effective address of a load or store with a known base (D-form, indexed, update).</summary>
    EffectiveAddress
}

/// <summary>
/// One constant the translator's fold gives at a guest instruction (docs/mod-system-phase4.md G5: the fold of
/// <c>BuildKnownUIntConstants</c>, with r13 / r2 seeded from the SDA bases). <see cref="Sources"/> are the folded values of
/// the instruction's register operands that came from computed instructions (not from <c>lis</c> / <c>li</c> or the SDA
/// bases): a value derived from a register that already points into a table is a step from a site, not a new site.
/// </summary>
public sealed record GuestFold(uint Address, uint Function, GuestFoldKind Kind, uint Value, IReadOnlyList<uint> Sources, string? Register);

/// <summary>
/// Every folded constant and effective address of the mapped functions (the matching rule's input, design 8.3). Each
/// function is lifted by the translator's own front end (<see cref="FunctionTranslator.BuildLinearIrForAnalysis"/>, no
/// leaf inlining), put into SSA, and folded like <c>CxxLinearCodeGenerator.BuildKnownUIntConstants</c>, with two
/// differences: r13 and r2, which the translator never folds, start as the SDA bases, and a call ends every volatile
/// register (r0, r3-r12), so no value is carried across a call the callee may have changed.
/// </summary>
public sealed class GuestFoldIndex
{
    private static readonly string[] CallClobbered = ["r0", "r3", "r4", "r5", "r6", "r7", "r8", "r9", "r10", "r11", "r12"];

    private GuestFoldIndex(IReadOnlyDictionary<uint, IReadOnlyList<GuestFold>> byAddress, int functions,
        IReadOnlyList<(uint Function, string Reason)> failed)
    {
        ByAddress = byAddress;
        Functions = functions;
        Failed = failed;
    }

    public IReadOnlyDictionary<uint, IReadOnlyList<GuestFold>> ByAddress { get; }
    public int Functions { get; }
    public IReadOnlyList<(uint Function, string Reason)> Failed { get; }

    public IReadOnlyList<GuestFold> At(uint address) => ByAddress.TryGetValue(address, out var folds) ? folds : [];

    public IEnumerable<GuestFold> All => ByAddress.Values.SelectMany(static folds => folds);

    public static GuestFoldIndex Build(GuestCode code, IEnumerable<uint>? functions = null, int? parallelism = null)
    {
        var translator = new FunctionTranslator(code.Image);
        var entries = (functions ?? code.FunctionStarts).Where(code.IsText).Distinct().Order().ToArray();
        var known = code.FunctionStarts.ToHashSet();
        var options = TranslationOptions.Default with
        {
            AllowUnsupportedInstructions = true,
            KnownFunctionEntryPoints = known,
            EnableLeafInlining = false,
            GenerateCxx = false
        };
        var results = new ConcurrentBag<GuestFold>();
        var failed = new ConcurrentBag<(uint, string)>();
        Parallel.ForEach(entries, new ParallelOptions { MaxDegreeOfParallelism = parallelism ?? Environment.ProcessorCount }, entry =>
        {
            try
            {
                var linear = translator.BuildLinearIrForAnalysis(entry, options);
                var ssa = new SsaTransformer().Convert(WithCallClobbers(linear)).Function;
                foreach (var fold in Fold(ssa, entry, code.SdaBase, code.Sda2Base))
                    results.Add(fold);
            }
            catch (Exception ex) when (ex is not OutOfMemoryException)
            {
                failed.Add((entry, ex.Message.Split('\n')[0]));
            }
        });

        var byAddress = results
            .GroupBy(static fold => fold.Address)
            .ToDictionary(
                static group => group.Key,
                static group => (IReadOnlyList<GuestFold>)group
                    .DistinctBy(static fold => (fold.Kind, fold.Value, fold.Register, string.Join(",", fold.Sources)))
                    .OrderBy(static fold => fold.Kind).ThenBy(static fold => fold.Value).ToArray());
        return new GuestFoldIndex(byAddress, entries.Length, failed.OrderBy(static item => item.Item1).ToArray());
    }

    private static IrFunction WithCallClobbers(IrFunction function)
    {
        var blocks = new List<IrBasicBlock>(function.Blocks.Count);
        foreach (var block in function.Blocks)
        {
            var instructions = new List<IrInstruction>(block.Instructions.Count);
            foreach (var instruction in block.Instructions)
            {
                instructions.Add(instruction);
                if (instruction is IrCall or IrIndirectCall)
                {
                    foreach (var register in CallClobbered)
                        instructions.Add(new IrAssign(register, IrValue.Register("__call_clobber")));
                }
            }
            blocks.Add(new IrBasicBlock(block.Label, instructions));
        }
        return new IrFunction(function.Name, function.EntryLabel, blocks);
    }

    private static bool IsGpr(string name) =>
        name.Length >= 2 && name[0] == 'r' && name.Skip(1).All(char.IsAsciiDigit) && int.Parse(name.AsSpan(1)) < 32;

    private static string Base(string name) => RegisterNameUtils.StripNumericSuffix(name);

    /// <summary>The fold over one SSA function; <paramref name="function"/> is the entry the folds are reported under.</summary>
    internal static IEnumerable<GuestFold> Fold(IrFunction ssa, uint function, uint sdaBase, uint sda2Base)
    {
        var defined = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var instruction in ssa.Blocks.SelectMany(static block => block.Instructions))
        {
            switch (instruction)
            {
                case IrAssign assign: defined.Add(assign.Destination); break;
                case IrBinary binary: defined.Add(binary.Destination); break;
                case IrLoad load: defined.Add(load.Destination); break;
                case IrCall { Destination.Length: > 0 } call: defined.Add(call.Destination); break;
                case IrIndirectCall { Destination.Length: > 0 } call: defined.Add(call.Destination); break;
                case IrPhi phi: defined.Add(phi.Destination); break;
            }
        }

        var constants = new Dictionary<string, uint>(StringComparer.OrdinalIgnoreCase);
        var immediate = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        bool Known(IrValue value, out uint result, out bool fromImmediate)
        {
            fromImmediate = false;
            if (value.Kind == "const" && value.Constant.HasValue)
            {
                result = unchecked((uint)value.Constant.Value);
                fromImmediate = true;
                return true;
            }
            if (value.Kind == "register" && value.RegisterName is { } name)
            {
                if (constants.TryGetValue(name, out result))
                {
                    fromImmediate = immediate.Contains(name);
                    return true;
                }
                if (!defined.Contains(name))
                {
                    var register = Base(name);
                    if (string.Equals(register, "r13", StringComparison.OrdinalIgnoreCase) ||
                        string.Equals(register, "r2", StringComparison.OrdinalIgnoreCase))
                    {
                        result = register.Equals("r13", StringComparison.OrdinalIgnoreCase) ? sdaBase : sda2Base;
                        constants[name] = result;
                        immediate.Add(name);
                        fromImmediate = true;
                        return true;
                    }
                }
            }
            result = 0;
            return false;
        }

        // The lifter writes each guest instruction's IR first and its IrTracePpc after it (before a terminator):
        // the folds seen since the last trace belong to the next one.
        var pending = new List<(GuestFoldKind Kind, uint Value, IReadOnlyList<uint> Sources, string? Register)>();
        foreach (var block in ssa.Blocks)
        {
            foreach (var instruction in block.Instructions)
            {
                switch (instruction)
                {
                    case IrTracePpc trace:
                        foreach (var (kind, value, sources, register) in pending)
                            yield return new GuestFold(trace.Address, function, kind, value, sources, register);
                        pending.Clear();
                        break;
                    case IrAssign assign when Known(assign.Value, out var value, out var fromImmediate):
                        constants[assign.Destination] = value;
                        if (fromImmediate)
                            immediate.Add(assign.Destination);
                        break;
                    case IrBinary binary when Known(binary.Left, out var left, out var leftImmediate) &&
                                              Known(binary.Right, out var right, out var rightImmediate) &&
                                              TryEvaluate(binary.Op, left, right, out var result):
                        constants[binary.Destination] = result;
                        if (IsGpr(Base(binary.Destination)) && binary.Op is "add" or "sub" or "or")
                        {
                            var sources = new List<uint>(2);
                            if (binary.Left.Kind == "register" && !leftImmediate)
                                sources.Add(left);
                            if (binary.Right.Kind == "register" && !rightImmediate)
                                sources.Add(right);
                            pending.Add((GuestFoldKind.Value, result, sources, Base(binary.Destination)));
                        }
                        break;
                    case IrLoad load when Known(IrValue.Register(load.Address.Base), out var baseValue, out var baseImmediate):
                        pending.Add((GuestFoldKind.EffectiveAddress, unchecked(baseValue + (uint)load.Address.Offset), baseImmediate ? [] : [baseValue], null));
                        break;
                    case IrStore store when Known(IrValue.Register(store.Address.Base), out var baseValue, out var baseImmediate):
                        pending.Add((GuestFoldKind.EffectiveAddress, unchecked(baseValue + (uint)store.Address.Offset), baseImmediate ? [] : [baseValue], null));
                        break;
                }
            }
        }
    }

    /// <summary>The operations of <c>CxxLinearCodeGenerator.TryEvaluateUIntBinary</c>.</summary>
    private static bool TryEvaluate(string op, uint left, uint right, out uint value)
    {
        value = op switch
        {
            "add" => unchecked(left + right),
            "sub" => unchecked(left - right),
            "and" => left & right,
            "or" => left | right,
            "xor" => left ^ right,
            "shl" => unchecked(left << (int)(right & 31)),
            "rotl" => unchecked((left << (int)(right & 31)) | (left >> (int)((32 - right) & 31))),
            "shr" => left >> (int)(right & 31),
            _ => 0
        };
        return op is "add" or "sub" or "and" or "or" or "xor" or "shl" or "shr" or "rotl";
    }
}
