using Translator.Core.Tables;

namespace Translator.Tests;

public sealed class TablesManifestTests
{
    // One row of every kind, every field used at least once.
    // Raw string literals take the line endings of the checkout (CRLF with autocrlf = true); the tests edit them with
    // "...\n" patterns, so they are normalised to LF (the parser itself accepts both).
    private static readonly string Manifest = """
        # test manifest
        [format]
        version = 1

        [[table]]
        name = "character.attributes"
        key = "character"
        address = 0x802EF460
        stride = 2
        rows = 24
        capacity = 256
        writable = false
        sites = [0x800737A0, 0x800737C0]
        end_sites = []
        data_refs = []

        [[table]]
        name = "stage.hooks"
        key = "stage"
        address = 0x8032A0F0
        stride = 0x4C
        rows = 34
        capacity = 256
        writable = false
        fill = "searched"
        sites = [0x80064184]
        end_sites = [0x80064200]
        data_refs = [0x80300000]
        anchors = [0x800735F4]

        [[table]]
        name = "texman.slots"
        key = "texman_slot"
        address = 0x803E3248
        stride = 4
        rows = 72
        capacity = 256
        writable = true
        fill = "zero"
        sites = []
        end_sites = []
        data_refs = []

        [[table]]
        name = "captain.folder"
        key = "captain"
        address = 0x80317E50
        stride = 4
        rows = 5
        capacity = 5
        writable = false
        relocate = false
        sites = []
        end_sites = []
        data_refs = []
        readers = [0x801A686C]

        [[bound]]
        at = 0x8018F740
        key = "character"
        vanilla = 0x18
        delta = -1
        over = "ids"
        body = "read"

        [[bound]]
        at = 0x802CC454
        key = "texman_slot"
        vanilla = 3
        delta = 0
        over = "entries"
        body = "write"
        step_bytes = 0x60
        row_bytes = 4

        [[limit]]
        at = [0x80171F94, 0x80171A84]
        key = "area"
        vanilla = 0x10

        [[limit]]
        at = [0x8007CB78]
        key = "character"
        vanilla = 0x18
        word = 0x802F051C

        [[quirk]]
        at = 0x80070ED4
        key = "character"
        flag = "variant_w_self"
        vanilla_id = 4
        test = "eq"

        [[quirk]]
        at = 0x80162E98
        key = "character"
        flag = "third_super"
        vanilla_id = [0, 1, 2, 3, 4, 5, 10]
        test = "tree"
        span = [0x80162E98, 0x80162EB8]

        [[quirk]]
        at = 0x8007665C
        key = "character"
        flag = "default_hidden"
        vanilla_id = [16, 18, 22, 23]
        test = "mask"
        mask = 0xC50000
        form = "andis."

        [[quirk]]
        at = 0x801BD6F8
        key = "character"
        flag = "character_cell"
        vanilla_id = 0x18
        test = "split"
        ranges = [[0x00, 0x18], [0x20, -1]]
        branch = "lt"

        [[quirk]]
        at = 0x801B307C
        key = "character"
        flag = "data_slot"
        test = "range"
        lo = 0x18
        hi = 0x1C

        [[quirk]]
        at = 0x8006517C
        key = "stage"
        flag = "as:0x3"
        vanilla_id = 3
        test = "arith"

        [[quirk]]
        at = 0x8018A8F8
        key = "character"
        flag = "event_byte"
        vanilla_id = 0x18
        test = "encoding"

        [[unmapped]]
        at = 0x801BA3C8
        key = "character"
        reason = "per-id array in a heap object"
        fallback = "hook"
        hook = "select.costume_pac"
        entry = 0x801BA25C
        proto = "void KSCharSelect::LoadCostumePac(KSCharSelect* this, s32 chara, s32 player)"
        kind = "internal"
        no_mod = "base body"

        [[unmapped]]
        at = 0x80073FF8
        key = "character"
        reason = "record accessor"
        fallback = "extended_record"
        hook = "record.route"
        entry = 0x80073FF8
        proto = "raw"
        kind = "record_route"
        no_mod = "base body"

        [[record_field]]
        name = "ranking.character"
        key = "character"
        offset = 0x740
        stride = 0x2C
        rows = 31
        count = 5
        width = 4
        empty = "none"

        [[record_field]]
        name = "captain.crew"
        key = "character"
        offset = 0x1A08
        stride = 0x30
        rows = 5
        count = 8
        width = 1
        empty = 0x19
        """.ReplaceLineEndings("\n");

    [Fact]
    public void ParsesEveryRowKindAndField()
    {
        var manifest = TablesManifest.Parse(Manifest);

        Assert.Equal(1, manifest.Version);
        Assert.Equal(4, manifest.Tables.Count);
        var attributes = manifest.Tables[0];
        Assert.Equal(("character.attributes", "character", 0x802EF460u, 2u, 24u, 256u), (attributes.Name, attributes.Key, attributes.Address, attributes.Stride, attributes.Rows, attributes.Capacity));
        Assert.True(attributes.Relocate);
        Assert.Equal(TableFill.Id, attributes.Fill);
        Assert.Equal(0x802EF490UL, attributes.End);
        Assert.Equal([0x800737A0u, 0x800737C0u], attributes.Sites);
        var hooks = manifest.Tables[1];
        Assert.Equal(TableFill.Searched, hooks.Fill);
        Assert.Equal([0x80064200u], hooks.EndSites);
        Assert.Equal([0x80300000u], hooks.DataRefs);
        Assert.Equal([0x800735F4u], hooks.Anchors);
        Assert.Equal(TableFill.Zero, manifest.Tables[2].Fill);
        Assert.True(manifest.Tables[2].Writable);
        var folder = manifest.Tables[3];
        Assert.False(folder.Relocate);
        Assert.Equal([0x801A686Cu], folder.Readers);
        Assert.Equal(3, manifest.RelocatedCount);
        Assert.Equal(3, manifest.SiteCount);

        Assert.Equal(2, manifest.Bounds.Count);
        Assert.Equal((0x8018F740u, 0x18u, -1, BoundOver.Ids, BoundBody.Read), (manifest.Bounds[0].At, manifest.Bounds[0].Vanilla, manifest.Bounds[0].Delta, manifest.Bounds[0].Over, manifest.Bounds[0].Body));
        Assert.Equal((0x60u, 4u), (manifest.Bounds[1].StepBytes!.Value, manifest.Bounds[1].RowBytes!.Value));

        Assert.Equal([0x80171F94u, 0x80171A84u], manifest.Limits[0].At);
        Assert.Null(manifest.Limits[0].Word);
        Assert.Equal(0x802F051Cu, manifest.Limits[1].Word);

        var quirks = manifest.Quirks;
        Assert.Equal([QuirkTest.Eq, QuirkTest.Tree, QuirkTest.Mask, QuirkTest.Split, QuirkTest.Range, QuirkTest.Arith, QuirkTest.Encoding],
            quirks.Select(static quirk => quirk.Test));
        Assert.Equal([4u], quirks[0].VanillaIds);
        Assert.False(quirks[0].VanillaIdIsList);
        Assert.Equal((0x80162E98u, 0x80162EB8u), (quirks[1].SpanStart!.Value, quirks[1].SpanEnd!.Value));
        Assert.True(quirks[1].VanillaIdIsList);
        Assert.Equal(0xC50000u, quirks[2].Mask);
        Assert.Equal("andis.", quirks[2].Form);
        Assert.Equal([new QuirkRange(0, 0x18), new QuirkRange(0x20, -1)], quirks[3].Ranges);
        Assert.Equal("lt", quirks[3].Branch);
        Assert.Equal((0x18u, 0x1Cu), (quirks[4].Lo!.Value, quirks[4].Hi!.Value));
        Assert.Empty(quirks[4].VanillaIds);

        Assert.Equal(2, manifest.Unmapped.Count);
        Assert.Equal(("hook", "select.costume_pac", 0x801BA25Cu, "internal"), (manifest.Unmapped[0].Fallback, manifest.Unmapped[0].Hook, manifest.Unmapped[0].Entry, manifest.Unmapped[0].Kind));
        Assert.Equal("record_route", manifest.Unmapped[1].Kind);

        Assert.Null(manifest.RecordFields[0].Empty);
        Assert.Equal(0x19u, manifest.RecordFields[1].Empty);
        Assert.Equal(1u, manifest.RecordFields[1].Width);
    }

    [Fact]
    public void RoundTripsThroughTheCanonicalText()
    {
        var manifest = TablesManifest.Parse(Manifest);
        var text = manifest.Serialize(["canonical"]);
        var again = TablesManifest.Parse(text);
        Assert.Equal(text, again.Serialize(["canonical"]));
        Assert.StartsWith("# canonical\n[format]\nversion = 1\n", text, StringComparison.Ordinal);
        Assert.DoesNotContain('\r', text);
        Assert.Equal(manifest.Tables.Select(static table => (table.Name, table.Fill, table.Relocate, table.Sites.Count, table.Readers.Count)),
            again.Tables.Select(static table => (table.Name, table.Fill, table.Relocate, table.Sites.Count, table.Readers.Count)));
        Assert.Equal(manifest.Quirks.Select(static quirk => (quirk.At, quirk.Test, string.Join(",", quirk.VanillaIds), quirk.VanillaIdIsList, quirk.Mask, quirk.Lo, quirk.Hi, quirk.Ranges.Count)),
            again.Quirks.Select(static quirk => (quirk.At, quirk.Test, string.Join(",", quirk.VanillaIds), quirk.VanillaIdIsList, quirk.Mask, quirk.Lo, quirk.Hi, quirk.Ranges.Count)));
        Assert.Equal(manifest.Limits.Select(static limit => limit.Word), again.Limits.Select(static limit => limit.Word));
        Assert.Equal(manifest.RecordFields.Select(static field => field.Empty), again.RecordFields.Select(static field => field.Empty));
        Assert.Equal(manifest.Bounds.Select(static bound => (bound.Delta, bound.StepBytes)), again.Bounds.Select(static bound => (bound.Delta, bound.StepBytes)));
    }

    [Fact]
    public void TheProjectsMapParsesAndRoundTrips()
    {
        var path = Path.Combine(ProjectPathsForTests.FindRepositoryRoot(), "projects", "opga", "tables.toml");
        var manifest = TablesManifest.Load(path);
        Assert.Equal(84, manifest.Tables.Count);   // phase 5 step 1: stage.side_cases; phase 6 step 1: the three character.secret_* tables
        Assert.Equal(13, manifest.Tables.Count(static table => !table.Relocate));
        Assert.True(manifest.Bounds.Count >= 65);
        Assert.True(manifest.Quirks.Count >= 138);
        Assert.Equal(118, manifest.Unmapped.Count);
        Assert.Equal(5, manifest.RecordFields.Count);
        Assert.Contains(manifest.Tables, static table => table.Name == "texman.slots" && table.Fill == TableFill.Zero);
        Assert.Contains(manifest.Tables, static table => table.Name == "stage.hooks" && table.Fill == TableFill.Searched);
        var text = manifest.Serialize();
        Assert.Equal(text, TablesManifest.Parse(text).Serialize());
    }

    private static string Refusal(string text) =>
        Assert.Throws<InvalidDataException>(() => TablesManifest.Parse(text)).Message;

    private const string Format = "[format]\nversion = 1\n";

    private static readonly string Table = """
        [[table]]
        name = "t"
        key = "character"
        address = 0x80300000
        stride = 4
        rows = 24
        capacity = 256
        writable = false
        sites = []
        end_sites = []
        data_refs = []
        """.ReplaceLineEndings("\n");

    [Theory]
    [InlineData("[[table]]\nname = \"t\"\n", "missing [format]")]
    [InlineData("[format]\nversion = 2\n", "format version 2 is not supported")]
    [InlineData("[format]\nversion = 1\nextra = 1\n", "unknown [format] key 'extra'")]
    [InlineData("[format]\nversion = 1\n[[tabel]]\nname = \"t\"\n", "unknown top-level key 'tabel'")]
    [InlineData("bound = 3\n[format]\nversion = 1\n", "'bound' must be written as [[bound]] tables")]
    public void RefusesABadDocument(string text, string expected) =>
        Assert.Contains(expected, Refusal(text), StringComparison.Ordinal);

    [Theory]
    [InlineData("colour = 1", "unknown [[table]] key 'colour'")]
    [InlineData("fill = \"sparse\"", "fill 'sparse' is not id, searched, order or zero")]
    [InlineData("fill = \"zero\"", "fill = \"zero\" is for a table the game writes itself")]
    [InlineData("readers = [0x80001000]", "'readers' is valid only with relocate = false")]
    [InlineData("anchors = [0x80001002]", "is not 4-aligned")]
    [InlineData("vanilla_id = 3", "unknown [[table]] key 'vanilla_id'")]
    public void RefusesABadTableKey(string line, string expected) =>
        Assert.Contains(expected, Refusal(Format + Table + "\n" + line + "\n"), StringComparison.Ordinal);

    [Fact]
    public void RefusesBadTableValues()
    {
        Assert.Contains("capacity 8 is below rows 24", Refusal(Format + Table.Replace("capacity = 256", "capacity = 8")), StringComparison.Ordinal);
        Assert.Contains("missing 'sites'", Refusal(Format + Table.Replace("sites = []\n", string.Empty)), StringComparison.Ordinal);
        Assert.Contains("'writable' must be true or false", Refusal(Format + Table.Replace("writable = false", "writable = 0")), StringComparison.Ordinal);
        Assert.Contains("table name 't' is used by 2 rows", Refusal(Format + Table + "\n" + Table), StringComparison.Ordinal);
        var inPlace = Table.Replace("writable = false", "writable = false\nrelocate = false");
        Assert.Contains("capacity 256 must equal rows 24", Refusal(Format + inPlace), StringComparison.Ordinal);
        Assert.Contains("'fill' is not valid for a table with relocate = false",
            Refusal(Format + inPlace.Replace("capacity = 256", "capacity = 24") + "\nfill = \"order\"\n"), StringComparison.Ordinal);
        Assert.Contains("is listed as a site and as an anchor", Refusal(Format + Table.Replace("sites = []", "sites = [0x80001000]") + "\nanchors = [0x80001000]\n"), StringComparison.Ordinal);
    }

    [Theory]
    [InlineData("at = 0x80001000\nkey = \"k\"\nflag = \"f\"\nvanilla_id = [1, 2]\ntest = \"eq\"", "compares one id")]
    [InlineData("at = 0x80001000\nkey = \"k\"\nflag = \"f\"\nvanilla_id = 1\ntest = \"eq\"\nspan = [0x80001000, 0x80001010]", "'span' is not valid for test = \"eq\"")]
    [InlineData("at = 0x80001000\nkey = \"k\"\nflag = \"f\"\nvanilla_id = 1\ntest = \"tree\"", "missing 'span' (test = \"tree\")")]
    [InlineData("at = 0x80001000\nkey = \"k\"\nflag = \"f\"\nvanilla_id = 1\ntest = \"tree\"\nspan = [0x80001010, 0x80001020]", "lies outside its span")]
    [InlineData("at = 0x80001000\nkey = \"k\"\nflag = \"f\"\nvanilla_id = 1\ntest = \"range\"\nlo = 1\nhi = 2", "'vanilla_id' is not valid for test = \"range\"")]
    [InlineData("at = 0x80001000\nkey = \"k\"\nflag = \"f\"\ntest = \"range\"\nlo = 4\nhi = 2", "range [0x4, 0x2) is empty")]
    [InlineData("at = 0x80001000\nkey = \"k\"\nflag = \"f\"\nvanilla_id = 1\ntest = \"split\"\nranges = [[0, 1]]", "missing 'branch'")]
    [InlineData("at = 0x80001000\nkey = \"k\"\nflag = \"f\"\nvanilla_id = 1\ntest = \"split\"\nranges = [[0x20, -1], [0, 1]]\nbranch = \"lt\"", "ascending and disjoint")]
    [InlineData("at = 0x80001000\nkey = \"k\"\nflag = \"f\"\nvanilla_id = 1\ntest = \"split\"\nranges = [[0, 1]]\nbranch = \"ne\"", "branch 'ne' is not lt, le, gt or ge")]
    [InlineData("at = 0x80001000\nkey = \"k\"\nflag = \"f\"\nvanilla_id = [1]\ntest = \"mask\"\nmask = 2\nform = \"or\"", "form 'or' is not")]
    [InlineData("at = 0x80001000\nkey = \"k\"\nflag = \"f\"\nvanilla_id = 1\ntest = \"same\"", "test 'same' is not eq, tree")]
    [InlineData("at = 0x80001002\nkey = \"k\"\nflag = \"f\"\nvanilla_id = 1\ntest = \"eq\"", "at 0x80001002 is not 4-aligned")]
    public void RefusesABadQuirk(string body, string expected) =>
        Assert.Contains(expected, Refusal(Format + "[[quirk]]\n" + body + "\n"), StringComparison.Ordinal);

    [Theory]
    [InlineData("[[bound]]\nat = 0x80001000\nkey = \"k\"\nvanilla = 1\ndelta = 0\nover = \"ids\"\nbody = \"read\"\nstep_bytes = 4", "'step_bytes' and 'row_bytes' come together")]
    [InlineData("[[bound]]\nat = 0x80001000\nkey = \"k\"\nvanilla = 1\ndelta = 0\nover = \"rows\"\nbody = \"read\"", "over 'rows' is not ids, entries or split")]
    [InlineData("[[bound]]\nat = 0x80001000\nkey = \"k\"\nvanilla = 1\nover = \"ids\"\nbody = \"read\"", "missing 'delta'")]
    [InlineData("[[limit]]\nat = []\nkey = \"k\"\nvanilla = 1", "'at' is empty")]
    [InlineData("[[limit]]\nat = 0x80001000\nkey = \"k\"\nvanilla = 1", "'at' must be an array of integers")]
    [InlineData("[[unmapped]]\nat = 0x80001000\nkey = \"k\"\nreason = \"r\"\nfallback = \"hook\"\nhook = \"h\"\nentry = 0x80001000\nproto = \"p\"\nkind = \"route\"\nno_mod = \"n\"", "kind 'route' is not internal")]
    [InlineData("[[unmapped]]\nat = 0x80001000\nkey = \"k\"\nreason = \"r\"\nfallback = \"thunk\"\nhook = \"h\"\nentry = 0x80001000\nproto = \"p\"\nkind = \"list\"\nno_mod = \"n\"", "fallback 'thunk' is not hook or extended_record")]
    [InlineData("[[record_field]]\nname = \"f\"\nkey = \"k\"\noffset = 0x2210\nstride = 4\nrows = 1\ncount = 4\nwidth = 4\nempty = \"none\"", "ends past the 0x2218-byte record")]
    [InlineData("[[record_field]]\nname = \"f\"\nkey = \"k\"\noffset = 0\nstride = 4\nrows = 1\ncount = 1\nwidth = 3\nempty = \"none\"", "width 3 is not 1, 2 or 4")]
    [InlineData("[[record_field]]\nname = \"f\"\nkey = \"k\"\noffset = 0\nstride = 4\nrows = 1\ncount = 1\nwidth = 1\nempty = 0x100", "does not fit 1 byte(s)")]
    [InlineData("[[record_field]]\nname = \"f\"\nkey = \"k\"\noffset = 0\nstride = 4\nrows = 1\ncount = 1\nwidth = 1\nempty = \"nothing\"", "'empty' is an integer")]
    public void RefusesOtherBadRows(string body, string expected) =>
        Assert.Contains(expected, Refusal(Format + body + "\n"), StringComparison.Ordinal);

    [Fact]
    public void AnErrorNamesItsLine()
    {
        var message = Refusal(Format + "\n" + Table + "\ncolour = 1\n");
        Assert.Contains("tables.toml:15: unknown [[table]] key 'colour'", message, StringComparison.Ordinal);
    }
}
