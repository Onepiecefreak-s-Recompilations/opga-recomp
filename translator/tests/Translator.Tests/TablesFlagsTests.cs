using Translator.Core.Tables;

namespace Translator.Tests;

/// <summary>
/// The registry fields of the quirk flags (mod system phase 4 step 3, docs/mod-system-phase4.md G8; design 8.1): the
/// vanilla id set of each field per test kind, value flags, "as:" names, one flag per exit, the mask rows, the
/// refusals, the emitted <c>tables_layout.cpp</c> rows, and the project's own map.
/// </summary>
public sealed class TablesFlagsTests
{
    private const string Format = "[format]\nversion = 1\n";

    private static string Quirk(uint at, string key, string flag, string test, string vanilla, string extra = "") => $"""

        [[quirk]]
        at = 0x{at:X8}
        key = "{key}"
        flag = "{flag}"
        test = "{test}"
        vanilla_id = {vanilla}
        {extra}

        """.ReplaceLineEndings("\n");   // LF on a CRLF checkout too: callers edit the text with "...\n" patterns

    private static TablesManifest Manifest(string body) => TablesManifest.Parse(Format + body);

    [Fact]
    public void GivesEachFieldItsVanillaIds()
    {
        var manifest = Manifest(
            Quirk(0x80001000, "character", "guard_special", "eq", "0x12") +
            Quirk(0x80001010, "character", "firearm_own_slot", "eq", "3") +
            Quirk(0x80001020, "character", "firearm_own_slot", "eq", "3") +
            Quirk(0x80001030, "character", "third_super", "tree", "[0, 1, 2, 3, 4, 5, 10]", "span = [0x80001030, 0x80001040]") +
            Quirk(0x80001040, "character", "ai_attack8_motion_gate|ai_attack1_motion_gate", "tree", "[0xE, 1]", "span = [0x80001040, 0x80001050]") +
            Quirk(0x80001050, "character", "duck_race_mount:4", "eq", "2") +
            Quirk(0x80001060, "character", "duck_race_mount:0x23", "eq", "0x11") +
            Quirk(0x80001070, "character", "default_hidden", "mask", "[16, 18]", "mask = 0x50000") +
            Quirk(0x80001080, "character", "data_slot", "range", "0", "lo = 0x18\nhi = 0x1C").Replace("vanilla_id = 0\n", "", StringComparison.Ordinal) +
            Quirk(0x80001090, "stage", "as:0x13|as:0x7", "tree", "[0x13, 7]", "span = [0x80001090, 0x800010A0]") +
            Quirk(0x800010A0, "stage", "as:0x1D-0x1E|as:0x1F-0x20", "tree", "[0x1D, 0x1E, 0x1F, 0x20]", "span = [0x800010A0, 0x800010B0]") +
            Quirk(0x800010B0, "stage", "as:0x3", "arith", "3") +
            Quirk(0x800010C0, "character", "event_byte", "encoding", "0x18"));
        var (sets, masks) = TablesFlags.Build(manifest);
        string Row(TableFlagSet set) => $"{set.Key} {set.Field} {set.Value:X} {(set.Mask ? "mask " : "")}[{string.Join(",", set.Ids.Select(static id => id.ToString("X")))}]";
        Assert.Equal(
        [
            "character ai_attack1_motion_gate 1 [1]",
            "character ai_attack8_motion_gate 1 [E]",
            "character default_hidden 1 mask [10,12]",
            "character duck_race_mount 4 [2]",
            "character duck_race_mount 23 [11]",
            "character firearm_own_slot 1 [3]",
            "character guard_special 1 [12]",
            "character third_super 1 [0,1,2,3,4,5,A]",
            "stage as:0x13 1 [13]",
            "stage as:0x1D-0x1E 1 [1D,1E]",
            "stage as:0x1F-0x20 1 [1F,20]",
            "stage as:0x3 1 [3]",
            "stage as:0x7 1 [7]"
        ], sets.Select(Row));
        Assert.Equal([new TableMaskRow(0x80001070, "character", "default_hidden", 0x50000)], masks);
    }

    [Fact]
    public void RefusesFlagsWithoutIds()
    {
        // Two flags, three ids: no position per flag.
        var twoForThree = Manifest(Quirk(0x80001000, "character", "a|b", "tree", "[1, 2, 3]", "span = [0x80001000, 0x80001010]"));
        Assert.Contains("flag 'a' has no id", Assert.Throws<InvalidDataException>(() => TablesFlags.Build(twoForThree)).Message);
        // An "as:" name outside the row's ids.
        var outside = Manifest(Quirk(0x80001000, "stage", "as:0x5", "eq", "4"));
        Assert.Contains("not in its vanilla_id", Assert.Throws<InvalidDataException>(() => TablesFlags.Build(outside)).Message);
        // One id, two values of one field.
        var twoValues = Manifest(Quirk(0x80001000, "character", "mount:4", "eq", "2") + Quirk(0x80001010, "character", "mount:5", "eq", "2"));
        Assert.Contains("two values of the field 'mount'", Assert.Throws<InvalidDataException>(() => TablesFlags.Build(twoValues)).Message);
        // A value flag of 0.
        var zero = Manifest(Quirk(0x80001000, "character", "mount:0", "eq", "2"));
        Assert.Contains("<field>:<value>", Assert.Throws<InvalidDataException>(() => TablesFlags.Build(zero)).Message);
    }

    [Fact]
    public void RendersTheFlagRows()
    {
        var manifest = Manifest(
            Quirk(0x80001000, "character", "third_super", "tree", "[0, 10]", "span = [0x80001000, 0x80001010]") +
            Quirk(0x80001010, "character", "no_treasure_unlock_3", "mask", "[14]", "mask = 0x4000\nform = \"rlwinm.\""));
        var layout = TablesLayout.Build(manifest);
        var table = TablesLayoutEmitter.Render(layout, TableRelocation.FromRewrites(layout, []), guard: false, "text")[1].Content;
        Assert.Contains("const uint32_t kFlagIds0[] = {0xEu};", table);
        Assert.Contains("const uint32_t kFlagIds1[] = {0x0u, 0xAu};", table);
        Assert.Contains("{\"character\", \"no_treasure_unlock_3\", 0x1u, true, kFlagIds0, 1u},", table);
        Assert.Contains("{\"character\", \"third_super\", 0x1u, false, kFlagIds1, 2u},", table);
        Assert.Contains("{0x80001010u, \"character\", \"no_treasure_unlock_3\", 0x4000u},", table);
        Assert.Contains("const ::mods::tables::Flags kOpgaFlags{kOpgaFlagSets, 2u, kOpgaMaskRows, 1u};", table);
        Assert.Contains("const ::mods::tables::FlagsRegistrar kOpgaFlagsRegistrar(&kOpgaFlags);", table);
    }

    [Fact]
    public void TheProjectsMapGivesEveryFlagItsIds()
    {
        var path = Path.Combine(ProjectPathsForTests.FindRepositoryRoot(), "projects", "opga", "tables.toml");
        var (sets, masks) = TablesFlags.Build(TablesManifest.Load(path));
        TableFlagSet Set(string key, string field, uint value = 1) => sets.Single(set => set.Key == key && set.Field == field && set.Value == value);
        Assert.Equal([0u, 1, 2, 3, 4, 5, 10], Set("character", "third_super").Ids);
        Assert.Equal([0xEu], Set("character", "ai_attack8_motion_gate").Ids);
        Assert.Equal([1u], Set("character", "ai_attack1_motion_gate").Ids);
        Assert.Equal([3u], Set("character", "ai_item_8000_seeker").Ids);
        Assert.Equal([9u], Set("character", "ai_low_hp_target_mode_2").Ids);
        Assert.Equal([2u], Set("character", "duck_race_mount", 4).Ids);
        Assert.Equal([0x11u], Set("character", "duck_race_mount", 0x23).Ids);
        Assert.Equal([2u, 0x11, 0x14], Set("character", "ride_sound_owner").Ids);
        Assert.Equal([4u, 0x23, 0x28], Set("support", "ride_sound_owner").Ids);
        Assert.Equal([5u, 6, 7], Set("special_game", "one_player").Ids);
        Assert.Equal([0x21u], Set("stage", "as:0x21").Ids);
        // Phase 5 step 1 (RQ1): the face-hit tree of Stage::Update 80062BF8 and the stage modules' own-id tests.
        Assert.Equal([8u, 9, 0xA, 0xC, 0xD, 0x10, 0x11], Set("stage", "face_hit").Ids);
        Assert.Equal([5u], Set("stage", "as:0x5").Ids);
        Assert.Equal([0xAu], Set("stage", "as:0xA").Ids);
        Assert.Equal([0x17u], Set("stage", "as:0x17").Ids);
        Assert.True(Set("stage", "face_hit").Mask == false);
        // Phase 6 step 1 (RQ1): the path builders' pack-b tree (three rows, one field) and the Gum Gum Storm tests.
        Assert.Equal([0u, 1, 3, 4], Set("character", "pack_b_per_costume").Ids);
        Assert.False(Set("character", "pack_b_per_costume").Mask);
        Assert.Equal([0u], Set("character", "gum_gum_storm").Ids);
        Assert.True(Set("character", "default_hidden").Mask);
        Assert.False(Set("character", "variant_e_self").Mask);
        Assert.DoesNotContain(sets, static set => set.Field is "data_slot" or "character_cell" or "event_byte");
        Assert.Contains(masks, static mask => mask.At == 0x8007412C && mask.Field == "no_treasure_unlock_3" && mask.Mask == 0x4000);
        Assert.Equal(2, masks.Count(static mask => mask.At == 0x8007665C));
    }
}
