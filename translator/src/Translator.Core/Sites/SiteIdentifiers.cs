using System.Globalization;
using System.Text;

namespace Translator.Core.Sites;

/// <summary>
/// The C++ name of a site: <c>mods::site::&lt;identifier&gt;</c>, the object the generated site table defines and runtime
/// code names with <c>OPGA_SITE(identifier)</c> (runtime/include/mods/sites.h). Site names contain <c>.</c> and
/// <c>::</c> and may contain <c>@</c> (docs/mod-system-phase0.md section C), so they are spelled out:
/// <c>.</c> is <c>_</c>, <c>::</c> is <c>__</c>, <c>@</c> is <c>_at_</c>, any other character outside
/// <c>[A-Za-z0-9_]</c> is <c>_xHH_</c> (its UTF-16 code in hex). <c>game.KSBattleMenu::OpenPortraits</c> is
/// <c>game_KSBattleMenu__OpenPortraits</c>, <c>sdk.OSReport@801F9E44</c> is <c>sdk_OSReport_at_801F9E44</c>.
/// </summary>
public static class SiteIdentifiers
{
    public static string Of(string name)
    {
        var output = new StringBuilder(name.Length + 8);
        for (var index = 0; index < name.Length; index++)
        {
            var character = name[index];
            if (character == ':' && index + 1 < name.Length && name[index + 1] == ':')
            {
                output.Append("__");
                index++;
            }
            else if (character == '.')
            {
                output.Append('_');
            }
            else if (character == '@')
            {
                output.Append("_at_");
            }
            else if (character is (>= 'A' and <= 'Z') or (>= 'a' and <= 'z') or (>= '0' and <= '9') or '_')
            {
                output.Append(character);
            }
            else
            {
                output.Append("_x").Append(((int)character).ToString("X2", CultureInfo.InvariantCulture)).Append('_');
            }
        }
        if (output.Length == 0 || char.IsAsciiDigit(output[0]))
            output.Insert(0, '_');
        return output.ToString();
    }
}
