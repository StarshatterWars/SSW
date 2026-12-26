namespace StarshatterWarsLauncher;

internal static class LaunchDestination
{
    internal static string? Argument(string? mode, bool fractalVerse) =>
        fractalVerse ? null : mode switch
        {
            "StrikeWing" => "-SSWMode=StrikeWing",
            "GROPOS" => "-SSWMode=GROPOS",
            "ModEditor" => "-SSWMode=ModEditor",
            _ => null
        };
}
