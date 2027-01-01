using System;
using System.IO;

namespace Translator.Tests;

// Per-run temp folders for the translator tests. A fixed folder such as %TEMP%/mkw_runtime_config_tests is shared by
// every checkout, so two worktrees running dotnet test at the same time write and read each other's files. Create
// names the folder "<stem>-<pid>-<guid>" and Dispose removes it (the C++ tests do the same in
// runtime/tests/test_temp_dir.h).
internal sealed class TestTempDir : IDisposable
{
    private TestTempDir(string path)
    {
        Path = path;
    }

    public string Path { get; }

    public static TestTempDir Create(string stem)
    {
        var path = System.IO.Path.Combine(
            System.IO.Path.GetTempPath(),
            $"{stem}-{Environment.ProcessId}-{Guid.NewGuid():N}");
        Directory.CreateDirectory(path);
        return new TestTempDir(path);
    }

    public void Dispose()
    {
        try
        {
            if (Directory.Exists(Path)) Directory.Delete(Path, recursive: true);
        }
        catch (IOException)
        {
            // A file still held open by a child process; the folder name is unique, so nothing else reads it.
        }
        catch (UnauthorizedAccessException)
        {
        }
    }
}
