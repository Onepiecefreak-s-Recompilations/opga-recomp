using System.Globalization;
using System.Text;

namespace Translator.Core.Sites;

/// <summary>A value of the TOML subset <see cref="SitesToml"/> reads, with the 1-based line it starts on.</summary>
public abstract record TomlValue(int Line)
{
    public abstract string TypeName { get; }
}

public sealed record TomlString(string Value, int Line) : TomlValue(Line)
{
    public override string TypeName => "string";
}

public sealed record TomlInteger(long Value, int Line) : TomlValue(Line)
{
    public override string TypeName => "integer";
}

public sealed record TomlBoolean(bool Value, int Line) : TomlValue(Line)
{
    public override string TypeName => "boolean";
}

public sealed record TomlArray(IReadOnlyList<TomlValue> Items, int Line, bool IsArrayOfTables = false) : TomlValue(Line)
{
    public override string TypeName => IsArrayOfTables ? "array of tables" : "array";
}

/// <summary>A table: the document root, a <c>[table]</c>, one <c>[[array]]</c> element or an inline table.</summary>
public sealed record TomlTable(IReadOnlyList<KeyValuePair<string, TomlValue>> Entries, int Line, bool IsInline = false)
    : TomlValue(Line)
{
    public override string TypeName => IsInline ? "inline table" : "table";

    public TomlValue? Get(string key)
    {
        foreach (var (name, value) in Entries)
        {
            if (name == key)
                return value;
        }
        return null;
    }
}

public sealed class TomlException(string source, int line, int column, string message)
    : FormatException($"{source}:{line}:{column}: {message}")
{
    public string SourceName { get; } = source;
    public int Line { get; } = line;
    public int Column { get; } = column;
    public string Reason { get; } = message;
}

/// <summary>
/// Strict reader for the TOML subset that <c>sites.toml</c> uses: comments, bare or basic-string keys (no dotted
/// keys), <c>[table]</c> and <c>[[array of tables]]</c> headers with one bare name, basic and literal single-line
/// strings, integers (decimal, <c>0x</c>, <c>0o</c>, <c>0b</c>, <c>_</c> separators), booleans, arrays (may span
/// lines) and single-line inline tables. Anything else (floats, dates, multi-line strings, dotted keys, a key or
/// table defined twice) is an error naming the line and column, never silently skipped.
/// </summary>
public static class SitesToml
{
    public static TomlTable Parse(string text, string sourceName = "sites.toml") =>
        new Parser(text, sourceName).ParseDocument();

    private sealed class MutableTable(int line, bool inline)
    {
        public readonly List<KeyValuePair<string, object>> Entries = [];
        public int Line { get; } = line;
        public bool Inline { get; } = inline;

        public object? Find(string key)
        {
            foreach (var (name, value) in Entries)
            {
                if (name == key)
                    return value;
            }
            return null;
        }
    }

    private sealed class MutableArrayOfTables(int line)
    {
        public readonly List<MutableTable> Tables = [];
        public int Line { get; } = line;
    }

    private sealed class Parser(string text, string source)
    {
        private int _position;
        private int _line = 1;
        private int _lineStart;

        public TomlTable ParseDocument()
        {
            var root = new MutableTable(1, inline: false);
            var current = root;
            var definedTables = new HashSet<string>(StringComparer.Ordinal);
            while (true)
            {
                SkipBlankAndComments();
                if (AtEnd)
                    break;
                if (Peek == '[')
                {
                    var headerLine = _line;
                    var headerColumn = Column;
                    var arrayOfTables = PeekAt(1) == '[';
                    Advance(arrayOfTables ? 2 : 1);
                    SkipInlineWhitespace();
                    var name = ParseKey();
                    SkipInlineWhitespace();
                    if (Peek == '.')
                        throw Error("dotted table names are not supported");
                    Expect(']');
                    if (arrayOfTables)
                        Expect(']');
                    EndOfLine();
                    var existing = root.Find(name);
                    if (arrayOfTables)
                    {
                        MutableArrayOfTables array;
                        if (existing is null)
                        {
                            array = new MutableArrayOfTables(headerLine);
                            root.Entries.Add(new(name, array));
                        }
                        else if (existing is MutableArrayOfTables found)
                        {
                            array = found;
                        }
                        else
                        {
                            throw new TomlException(source, headerLine, headerColumn,
                                $"'{name}' is already defined and is not an array of tables");
                        }
                        current = new MutableTable(headerLine, inline: false);
                        array.Tables.Add(current);
                    }
                    else
                    {
                        if (existing is not null || !definedTables.Add(name))
                            throw new TomlException(source, headerLine, headerColumn, $"'{name}' is already defined");
                        current = new MutableTable(headerLine, inline: false);
                        root.Entries.Add(new(name, current));
                    }
                    continue;
                }

                ParseKeyValue(current);
                EndOfLine();
            }
            return Freeze(root);
        }

        private void ParseKeyValue(MutableTable table)
        {
            var keyLine = _line;
            var keyColumn = Column;
            var key = ParseKey();
            SkipInlineWhitespace();
            if (Peek == '.')
                throw Error("dotted keys are not supported");
            Expect('=');
            SkipInlineWhitespace();
            var value = ParseValue();
            if (table.Find(key) is not null)
                throw new TomlException(source, keyLine, keyColumn, $"key '{key}' is defined twice");
            table.Entries.Add(new(key, value));
        }

        private string ParseKey()
        {
            if (Peek == '"')
                return ParseBasicString();
            if (Peek == '\'')
                return ParseLiteralString();
            var start = _position;
            while (!AtEnd && IsBareKeyChar(Peek))
                Advance(1);
            if (start == _position)
                throw Error(AtEnd ? "expected a key, found the end of the file" : $"expected a key, found '{Peek}'");
            return text[start.._position];
        }

        private object ParseValue()
        {
            if (AtEnd)
                throw Error("expected a value, found the end of the file");
            var line = _line;
            switch (Peek)
            {
                case '"':
                    if (PeekAt(1) == '"' && PeekAt(2) == '"')
                        throw Error("multi-line strings are not supported");
                    return new TomlString(ParseBasicString(), line);
                case '\'':
                    if (PeekAt(1) == '\'' && PeekAt(2) == '\'')
                        throw Error("multi-line strings are not supported");
                    return new TomlString(ParseLiteralString(), line);
                case '[':
                    return ParseArray();
                case '{':
                    return ParseInlineTable();
            }

            var start = _position;
            var column = Column;
            while (!AtEnd && !IsValueTerminator(Peek))
                Advance(1);
            var token = text[start.._position];
            if (token == "true")
                return new TomlBoolean(true, line);
            if (token == "false")
                return new TomlBoolean(false, line);
            if (TryParseInteger(token, out var integer))
                return new TomlInteger(integer, line);
            throw new TomlException(source, line, column, token.Length == 0
                ? $"expected a value, found '{Peek}'"
                : $"unsupported value '{token}' (strings, integers, booleans, arrays and inline tables only)");
        }

        private List<object> ParseArrayItems()
        {
            var items = new List<object>();
            while (true)
            {
                SkipBlankAndComments();
                if (AtEnd)
                    throw Error("unterminated array");
                if (Peek == ']')
                {
                    Advance(1);
                    return items;
                }
                items.Add(ParseValue());
                SkipBlankAndComments();
                if (Peek == ',')
                {
                    Advance(1);
                    continue;
                }
                if (Peek == ']')
                {
                    Advance(1);
                    return items;
                }
                throw Error(AtEnd ? "unterminated array" : $"expected ',' or ']' in an array, found '{Peek}'");
            }
        }

        private object ParseArray()
        {
            var line = _line;
            Advance(1);
            var items = ParseArrayItems();
            return new PendingArray(items, line);
        }

        private object ParseInlineTable()
        {
            var table = new MutableTable(_line, inline: true);
            Advance(1);
            SkipInlineWhitespace();
            if (Peek == '}')
            {
                Advance(1);
                return table;
            }
            while (true)
            {
                SkipInlineWhitespace();
                if (AtEnd || Peek is '\n' or '\r')
                    throw Error("inline tables must end on the line they start on");
                ParseKeyValue(table);
                SkipInlineWhitespace();
                if (Peek == ',')
                {
                    Advance(1);
                    SkipInlineWhitespace();
                    if (Peek == '}')
                        throw Error("trailing comma in an inline table");
                    continue;
                }
                if (Peek == '}')
                {
                    Advance(1);
                    return table;
                }
                throw Error(AtEnd || Peek is '\n' or '\r'
                    ? "inline tables must end on the line they start on"
                    : $"expected ',' or '}}' in an inline table, found '{Peek}'");
            }
        }

        private string ParseBasicString()
        {
            Advance(1);
            var builder = new StringBuilder();
            while (true)
            {
                if (AtEnd || Peek is '\n' or '\r')
                    throw Error("unterminated string");
                var character = Peek;
                if (character == '"')
                {
                    Advance(1);
                    return builder.ToString();
                }
                if (character == '\\')
                {
                    Advance(1);
                    if (AtEnd)
                        throw Error("unterminated string");
                    var escape = Peek;
                    Advance(1);
                    switch (escape)
                    {
                        case 'b': builder.Append('\b'); break;
                        case 't': builder.Append('\t'); break;
                        case 'n': builder.Append('\n'); break;
                        case 'f': builder.Append('\f'); break;
                        case 'r': builder.Append('\r'); break;
                        case '"': builder.Append('"'); break;
                        case '\\': builder.Append('\\'); break;
                        case 'u': builder.Append(ParseUnicodeEscape(4)); break;
                        case 'U': builder.Append(ParseUnicodeEscape(8)); break;
                        default: throw Error($"unknown escape '\\{escape}'");
                    }
                    continue;
                }
                if (char.IsControl(character) && character != '\t')
                    throw Error("control character in a string");
                builder.Append(character);
                Advance(1);
            }
        }

        private string ParseUnicodeEscape(int digits)
        {
            if (_position + digits > text.Length)
                throw Error("truncated unicode escape");
            var hex = text.Substring(_position, digits);
            if (!int.TryParse(hex, NumberStyles.AllowHexSpecifier, CultureInfo.InvariantCulture, out var code) ||
                code is < 0 or > 0x10FFFF || code is >= 0xD800 and <= 0xDFFF)
                throw Error($"invalid unicode escape '{hex}'");
            Advance(digits);
            return char.ConvertFromUtf32(code);
        }

        private string ParseLiteralString()
        {
            Advance(1);
            var start = _position;
            while (true)
            {
                if (AtEnd || Peek is '\n' or '\r')
                    throw Error("unterminated string");
                if (Peek == '\'')
                {
                    var value = text[start.._position];
                    Advance(1);
                    return value;
                }
                Advance(1);
            }
        }

        private static bool TryParseInteger(string token, out long value)
        {
            value = 0;
            if (token.Length == 0)
                return false;
            var negative = false;
            var body = token;
            if (body[0] is '+' or '-')
            {
                negative = body[0] == '-';
                body = body[1..];
            }
            var radix = 10;
            if (body.Length > 2 && body[0] == '0' && body[1] is 'x' or 'o' or 'b')
            {
                if (token[0] is '+' or '-')
                    return false;
                radix = body[1] switch { 'x' => 16, 'o' => 8, _ => 2 };
                body = body[2..];
            }
            else if (body.Length > 1 && body[0] == '0')
            {
                return false; // leading zeros are not TOML
            }
            if (body.Length == 0 || body[0] == '_' || body[^1] == '_' || body.Contains("__", StringComparison.Ordinal))
                return false;
            ulong accumulator = 0;
            foreach (var character in body)
            {
                if (character == '_')
                    continue;
                var digit = character switch
                {
                    >= '0' and <= '9' => character - '0',
                    >= 'a' and <= 'f' => character - 'a' + 10,
                    >= 'A' and <= 'F' => character - 'A' + 10,
                    _ => 99
                };
                if (digit >= radix)
                    return false;
                try
                {
                    accumulator = checked(accumulator * (ulong)radix + (ulong)digit);
                }
                catch (OverflowException)
                {
                    return false;
                }
            }
            if (radix == 10)
            {
                if (negative ? accumulator > 1UL + long.MaxValue : accumulator > long.MaxValue)
                    return false;
                value = negative ? (long)(0 - accumulator) : (long)accumulator;
                return true;
            }
            if (accumulator > long.MaxValue)
                return false;
            value = (long)accumulator;
            return true;
        }

        private void SkipInlineWhitespace()
        {
            while (!AtEnd && Peek is ' ' or '\t')
                Advance(1);
        }

        private void SkipBlankAndComments()
        {
            while (!AtEnd)
            {
                var character = Peek;
                if (character is ' ' or '\t')
                {
                    Advance(1);
                }
                else if (character == '#')
                {
                    SkipComment();
                }
                else if (character == '\r' && PeekAt(1) == '\n')
                {
                    Advance(2);
                    NewLine();
                }
                else if (character == '\n')
                {
                    Advance(1);
                    NewLine();
                }
                else
                {
                    return;
                }
            }
        }

        private void SkipComment()
        {
            while (!AtEnd && Peek is not '\n' and not '\r')
            {
                if (char.IsControl(Peek) && Peek != '\t')
                    throw Error("control character in a comment");
                Advance(1);
            }
        }

        private void EndOfLine()
        {
            SkipInlineWhitespace();
            if (AtEnd)
                return;
            if (Peek == '#')
                SkipComment();
            if (AtEnd)
                return;
            if (Peek == '\r' && PeekAt(1) == '\n')
            {
                Advance(2);
                NewLine();
                return;
            }
            if (Peek == '\n')
            {
                Advance(1);
                NewLine();
                return;
            }
            throw Error($"expected the end of the line, found '{Peek}'");
        }

        private void Expect(char character)
        {
            if (AtEnd || Peek != character)
                throw Error(AtEnd ? $"expected '{character}', found the end of the file" : $"expected '{character}', found '{Peek}'");
            Advance(1);
        }

        private TomlValue Freeze(object value) => value switch
        {
            TomlValue scalar => scalar,
            PendingArray array => new TomlArray(array.Items.Select(Freeze).ToArray(), array.Line),
            MutableArrayOfTables tables => new TomlArray(tables.Tables.Select(Freeze).ToArray(), tables.Line, IsArrayOfTables: true),
            MutableTable table => Freeze(table),
            _ => throw new InvalidOperationException($"unexpected TOML node {value.GetType().Name}")
        };

        private TomlTable Freeze(MutableTable table) => new(
            table.Entries.Select(entry => new KeyValuePair<string, TomlValue>(entry.Key, Freeze(entry.Value))).ToArray(),
            table.Line,
            table.Inline);

        private static bool IsBareKeyChar(char character) =>
            character is >= 'A' and <= 'Z' or >= 'a' and <= 'z' or >= '0' and <= '9' or '_' or '-';

        private static bool IsValueTerminator(char character) =>
            character is ' ' or '\t' or '\r' or '\n' or ',' or ']' or '}' or '#';

        private bool AtEnd => _position >= text.Length;
        private char Peek => _position < text.Length ? text[_position] : '\0';
        private char PeekAt(int offset) => _position + offset < text.Length ? text[_position + offset] : '\0';
        private int Column => _position - _lineStart + 1;

        private void Advance(int count) => _position += count;

        private void NewLine()
        {
            _line++;
            _lineStart = _position;
        }

        private TomlException Error(string message) => new(source, _line, Column, message);

        private sealed record PendingArray(List<object> Items, int Line);
    }
}
