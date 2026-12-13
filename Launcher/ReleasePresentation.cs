using System.IO;
using System.Text.Json;
namespace StarshatterWarsLauncher;
internal static class ReleasePresentation
{
    internal static string AsciiText(string? value)
    {
        if (string.IsNullOrEmpty(value)) return string.Empty;

        // Older feeds may contain punctuation already misdecoded as Windows-1252.
        string text = value.Replace("\u00C2\u00B7", "-")
            .Replace("\u00E2\u20AC\u201C", "-").Replace("\u00E2\u20AC\u201D", "-")
            .Replace("\u00E2\u20AC\u00A6", "...").Replace("\u00E2\u20AC\u2122", "'")
            .Replace("\u2013", "-").Replace("\u2014", "-").Replace("\u00B7", "-")
            .Replace("\u2022", "-").Replace("\u2026", "...").Replace("\u00D7", "x")
            .Replace("\u2018", "'").Replace("\u2019", "'")
            .Replace("\u201C", "\"").Replace("\u201D", "\"").Replace('\u00A0', ' ');

        return new string(text.Normalize(System.Text.NormalizationForm.FormD)
            .Where(c => c is >= ' ' and <= '~' or '\r' or '\n' or '\t').ToArray());
    }

    internal const string DefaultWarning = "Work in progress. This alpha build may contain bugs, crashes, incomplete features and save incompatibilities. Gameplay and balance may change.";
    private static readonly Lazy<(string Stage,string Warning)> Info = new(() =>
    {
        try
        {
            using var doc=JsonDocument.Parse(File.ReadAllText(Path.Combine(AppContext.BaseDirectory,"release-info.json")));
            string stage=doc.RootElement.GetProperty("stage").GetString() ?? "Alpha Phase 7";
            string warning=doc.RootElement.GetProperty("warning").GetString() ?? DefaultWarning;
            return (string.IsNullOrWhiteSpace(stage)?"Alpha Phase 7":stage,string.IsNullOrWhiteSpace(warning)?DefaultWarning:warning);
        }
        catch(Exception ex) when(ex is IOException or UnauthorizedAccessException or JsonException or KeyNotFoundException or InvalidOperationException)
        { return ("Alpha Phase 7",DefaultWarning); }
    });
    internal static string Stage => Info.Value.Stage;
    internal static string Warning => Info.Value.Warning;
    internal static string Version(string build) => $"{Stage} | Build {build}";
}
