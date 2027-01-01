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
                var previous=starts.ElementAtOrDefault(startIndex);
                starts.Clear();
                foreach (var row in response.RootElement.GetProperty("starts").EnumerateArray())
                {
                    var id = row.GetProperty("campaignId").GetString();
                    if (id != "2") continue;
                    const string title = "Operation Highland";
                    var seconds = row.GetProperty("startsAtUtc").GetInt64();
                    starts.Add(new(id,title,DateTimeOffset.FromUnixTimeSeconds(seconds),seconds>now));
                }
                starts.Sort((a,b) => a.Future != b.Future ? (a.Future ? -1 : 1) : a.Future ? a.At.CompareTo(b.At) : b.At.CompareTo(a.At));
                startIndex = previous is null || startIndex==0 ? 0 : Math.Max(0,starts.IndexOf(previous));
                ShowStart();
            }
            catch (Exception ex) when (ex is HttpRequestException or OperationCanceledException or
                JsonException or FormatException or InvalidOperationException or KeyNotFoundException or
                ArgumentOutOfRangeException or IOException)
            {
                starts.Clear();
                startIndex=0;
                ShowStart(false);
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

    private void ShowStart(bool online = true)
    {
        MoreStarts.Visibility = starts.Count > 1 ? Visibility.Visible : Visibility.Collapsed;
        if (starts.Count == 0)
        {
            StartLabel.Text = "02   /   PUBLIC CAMPAIGN";
            StartTime.Text = online ? "No public start scheduled" : "Schedule unavailable";
            return;
        }
        var item = starts[startIndex];
        StartLabel.Text = item.Future ? "02   /   UPCOMING" : "02   /   LAUNCHED";
        StartTime.Text = $"{item.At.ToLocalTime():ddd, dd MMM yyyy  HH:mm} local\n{item.At:dd MMM  HH:mm} UTC";
        MoreStarts.Content = $"Next   {startIndex+1} / {starts.Count}";
    }
}
