using System.IO;
using System.Net.Http;
using System.Text.Json;
using System.Windows;
using System.Windows.Media.Imaging;

namespace StarshatterWarsLauncher;

public partial class MainWindow
{
    private sealed record PublicStart(string Id, string Title, DateTimeOffset At, bool Future);
    private readonly List<PublicStart> starts = new();
    private int startIndex;

    private async Task MonitorStartsAsync()
    {
        var token = closing.Token;
        while (!token.IsCancellationRequested)
        {
            try
            {
                if (remoteMonitor == null) { await Task.Delay(2000,token); continue; }
                using var response = JsonDocument.Parse(await remoteMonitor.StartsAsync(token));
                var now = response.RootElement.GetProperty("nowUtc").GetInt64();
                starts.Clear();
                foreach (var row in response.RootElement.GetProperty("starts").EnumerateArray())
                {
                    var id = row.GetProperty("campaignId").GetString();
                    var title = id switch {
                        "2" => "Operation Highland", "3" => "Operation Shining Fortress",
                        "4" => "Operation Firestorm", "5" => "Operation Nightfall", _ => null };
                    if (title is null || id is null) continue;
                    var seconds = row.GetProperty("startsAtUtc").GetInt64();
                    starts.Add(new(id,title,DateTimeOffset.FromUnixTimeSeconds(seconds),seconds>now));
                }
                startIndex = 0;
                ShowStart();
            }
            catch (Exception ex) when (ex is HttpRequestException or OperationCanceledException or
                JsonException or FormatException or InvalidOperationException or KeyNotFoundException or
                ArgumentOutOfRangeException or IOException)
            {
                starts.Clear();
                StartCard.Visibility = Visibility.Collapsed;
            }
            try { await Task.Delay(60000,token); }
            catch (OperationCanceledException) { return; }
        }
    }

    private void NextStart_Click(object sender, RoutedEventArgs e)
    {
        if (starts.Count == 0) return;
        startIndex = (startIndex+1)%starts.Count;
        ShowStart();
    }

    private void ShowStart()
    {
        StartCard.Visibility = starts.Count == 0 ? Visibility.Collapsed : Visibility.Visible;
        if (starts.Count == 0) return;
        var item = starts[startIndex];
        StartArt.Source = new BitmapImage(new Uri($"pack://application:,,,/Campaign{item.Id}.png"));
        StartTitle.Text = item.Title;
        StartLabel.Text = item.Future ? "PUBLIC CAMPAIGN   /   UPCOMING" : "PUBLIC CAMPAIGN   /   LAUNCHED";
        StartTime.Text = $"{item.At.ToLocalTime():ddd, dd MMM yyyy  HH:mm} local   ·   {item.At:dd MMM HH:mm} UTC";
        MoreStarts.Visibility = starts.Count > 1 ? Visibility.Visible : Visibility.Collapsed;
        MoreStarts.Content = $"Next   {startIndex+1} / {starts.Count}";
    }
}
