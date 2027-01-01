using System.IO;
using System.Net.Http;
using System.Text.Json;
using System.Windows;
using System.Windows.Controls;

namespace StarshatterWarsLauncher;

public partial class MainWindow
{
    private sealed record PublicStart(string Id, string Title, DateTimeOffset At, bool Future);
    private readonly List<PublicStart> starts = new();
    private int startIndex;

    private void WatchBriefing(object sender, RoutedEventArgs e)
    {
        if (sender is not Button { Tag: string film } ||
            film is not ("Highland" or "Fortress" or "Firestorm" or "Nightfall")) return;
        var video = new MediaElement { LoadedBehavior = MediaState.Manual, UnloadedBehavior = MediaState.Close };
        var viewer = new Window {
            Owner = this, Title = "Campaign introduction - " + film, Content = video,
            Background = System.Windows.Media.Brushes.Black, WindowStartupLocation = WindowStartupLocation.CenterOwner,
            Width = Math.Min(1080, ActualWidth), Height = Math.Min(648, ActualHeight)
        };
        bool paused = false, resume = musicEnabled;
        if (resume) StopMusic();
        video.MediaEnded += (_, _) => viewer.Close();
        video.MediaFailed += (_, _) => {
            if (!viewer.IsVisible) return;
            MessageBox.Show(viewer, "Unable to play the campaign introduction.", viewer.Title);
            viewer.Close();
        };
        viewer.PreviewKeyDown += (_, key) => {
            if (key.Key == System.Windows.Input.Key.Escape) viewer.Close();
            if (key.Key == System.Windows.Input.Key.Space) {
                if (key.IsRepeat) return;
                paused = !paused;
                if (paused) video.Pause(); else video.Play();
            }
        };
        viewer.Loaded += (_, _) => {
            video.Source = new Uri(Path.Combine(AppContext.BaseDirectory,"Briefings",film+".mp4"));
            video.Play();
        };
        try { viewer.ShowDialog(); }
        finally {
            video.Close();
            if (resume && !closing.IsCancellationRequested) StartMusic();
        }
    }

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
