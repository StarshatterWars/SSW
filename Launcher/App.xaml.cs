using System.Configuration;
using System.Data;
using System.Windows;

namespace StarshatterWarsLauncher;

/// <summary>
/// Interaction logic for App.xaml
/// </summary>
public partial class App : Application
{
    public App()
    {
        var args = Environment.GetCommandLineArgs().Skip(1).ToArray();
#if SSW_PACKAGE_PROBE
        if (args.FirstOrDefault() == "--verify-universe") Environment.Exit(UniverseProbe.Run(args));
        if (args.FirstOrDefault() is "--verify-package" or "--profile-orion" or "--profile-career")
            Environment.Exit(GameClient.VerifyPackage(args));
#endif
        if (args.FirstOrDefault() != WslEconomy.Guard) return;
        if (args.Length != 3 || !string.Equals(args[1], EconomyServerManager.StateDirectory, StringComparison.OrdinalIgnoreCase))
            Environment.Exit(2);
        Environment.Exit(WslEconomy.Run(args));
    }
}

