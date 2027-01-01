using System.Collections.ObjectModel;
using System.Reflection;
using Avalonia.Threading;
using MeshTrail.App.Views;
using MeshTrail.Core.Chats;
using MeshTrail.Core.Connection;
using MeshTrail.Core.Protocol;
using MeshTrail.Platform;

namespace MeshTrail.App;

public sealed record MainTimings
{
    /// <summary>How often the shown ages move on.</summary>
    public TimeSpan Tick { get; init; } = TimeSpan.FromSeconds(1);
    /// <summary>The Android app's pace: readings every 3 seconds while they are on screen, else every 30.</summary>
    public TimeSpan ReadShown { get; init; } = TimeSpan.FromSeconds(3);
    public TimeSpan ReadHidden { get; init; } = TimeSpan.FromSeconds(30);
    public TimeSpan TryAgain { get; init; } = TimeSpan.FromSeconds(15);
    public TimeSpan ScanAgain { get; init; } = TimeSpan.FromSeconds(3);
    /// <summary>A board that sent nothing for this long leaves the list.</summary>
    public TimeSpan Gone { get; init; } = TimeSpan.FromSeconds(15);
    /// <summary>"Need assistance" goes when its button is held so long, or pressed again within the last of these, but not at once.</summary>
    public TimeSpan UrgentHold { get; init; } = TimeSpan.FromSeconds(1);
    public TimeSpan UrgentPause { get; init; } = TimeSpan.FromMilliseconds(500);
    public TimeSpan UrgentArmed { get; init; } = TimeSpan.FromSeconds(3);
    public SessionTimings Session { get; init; } = new();
    public ChatTimings Chats { get; init; } = new();
}

/// <summary>
/// The running app: finds and sets up a device, keeps the connection, reads it, and says what the window shows. All of it
/// runs on the window's thread; what Bluetooth calls from elsewhere is posted there first.
/// </summary>
public sealed partial class Main(IComputer computer, ISessionLog log, MainTimings? timings = null, TimeProvider? time = null) : IAsyncDisposable
{
    private enum Screen { Messages, Contacts, Device }

    private readonly MainTimings times = timings ?? new();
    private readonly TimeProvider clock = time ?? TimeProvider.System;
    private readonly long started = (time ?? TimeProvider.System).GetTimestamp();
    private readonly CancellationTokenSource closing = new();
    private readonly ObservableCollection<NearbyDevice> nearby = [];
    private readonly Dictionary<BoardAddress, (NearbyDevice Row, TimeSpan At)> found = [];
    private readonly Field digits = new();
    private readonly Field name = new();

    private SetupStep? step;
    private Screen screen = Screen.Messages;
    private object? dialog;
    private string notice = "";
    private bool typing;
    private bool saving;
    private int saves;

    private CancellationTokenSource? finding;
    private Task findTask = Task.CompletedTask;
    private TimeSpan findingSince;
    private bool bluetoothOff;
    private CancellationTokenSource? pairing;
    private TaskCompletionSource<string?>? digitsAsked;
    private NearbyDevice? chosen;

    private SavedBoard? board;
    private BoardSession? session;
    private CancellationTokenSource? connecting;
    private Task connectTask = Task.CompletedTask;
    private TimeSpan connectedAt;
    private string? savedName;
    private string? region;
    private Readings readings = new();
    private TimeSpan readAt = TimeSpan.MinValue;
    private bool reading;

    public static string Version { get; } =
        typeof(Main).Assembly.GetCustomAttribute<AssemblyInformationalVersionAttribute>()!.InformationalVersion.Split('+')[0];

    public ShellModel Shell { get; private set; } = new(new SetupPage([], 0, [], [], null, ""));
    public event Action<ShellModel>? Changed;

    public double TextSize => computer.TextSize;

    private TimeSpan Now => clock.GetElapsedTime(started);
    private ConnectionState Link => session?.State ?? (connecting is null ? ConnectionState.Disconnected : ConnectionState.Reconnecting);

    public void Start()
    {
        log.Write("app_start", Version);
        try
        {
            board = computer.Boards.Load().LastOrDefault();
        }
        catch (InvalidDataException e)
        {
            log.Write("boards_unreadable");
            computer.Boards.SetAside();
            notice = $"{e.Message} Set up your device again.";
        }
        LoadChats();
        if (board is null) StartFinding();
        else StartConnecting();
        Run(TickAsync);
        Show();
    }

    // ------------------------------------------------------------------ what the person does

    /// <summary>One entry for buttons and shortcuts. An action that doesn't fit the page does nothing.</summary>
    public void Do(string action, object? about = null)
    {
        switch (action)
        {
            case "help":
                dialog ??= new HelpDialog(Shell.Keys);
                break;
            case "cancel":
                if (saving) return;
                if (DoQuick(action, about)) break;
                if (dialog is YourCodeDialog or EnterCodeDialog) StopStarting();
                else if (dialog is not null) dialog = null;
                else if (editing is not null) editing = null;
                else if (pairing is not null) CancelPairing();
                else if (step == SetupStep.Pair) LeaveSetup(); // paired, but it doesn't answer
                break;
            case "theme":
                Run(() => { computer.Light = !computer.Light; return Task.CompletedTask; });
                break;
            case "settings":
                dialog ??= Settings();
                break;
            case "look-terminal" or "look-bubbles" when dialog is SettingsDialog:
                Run(() => { computer.Bubbles = action == "look-bubbles"; return Task.CompletedTask; });
                break;
            case "colors-dark" or "colors-light" when dialog is SettingsDialog:
                Run(() => { computer.Light = action == "colors-light"; return Task.CompletedTask; });
                break;
            case "urgent-hold" or "urgent-twice" when dialog is SettingsDialog:
                Run(() => { computer.PressTwice = action == "urgent-twice"; return Task.CompletedTask; });
                break;
            case "pick" when step == SetupStep.Find && about is NearbyDevice device:
                Run(() => PairAsync(device));
                break;
            case "pair" when digitsAsked is not null:
                SendDigits();
                break;
            case "save-name" when dialog is NameDialog || step == SetupStep.Name:
                Run(SaveNameAsync);
                break;
            case "save-region" when step == SetupStep.Region:
                Run(SaveRegionAsync);
                break;
            case "forget-now" when dialog is ForgetDialog:
                Run(ForgetAsync);
                break;
            case "page1" or "page2" or "page3" when step is null && dialog is null:
                screen = (Screen)(action[^1] - '1');
                notice = "";
                break;
            case "open-assistance" when step is null && Book.Assistance is { } from:
                if (dialog is YourCodeDialog or EnterCodeDialog) StopStarting();
                dialog = null;
                screen = Screen.Messages;
                OpenChat(from);
                break;
            case "refresh" when OnDevicePage:
                readAt = TimeSpan.MinValue;
                Read();
                break;
            case "change-name" when OnDevicePage:
                if (Link != ConnectionState.Connected) { notice = "Your device is not connected."; break; }
                name.Text = savedName ?? "";
                notice = "";
                dialog = new NameDialog(name);
                break;
            case "forget" when OnDevicePage:
                dialog = new ForgetDialog();
                break;
            default:
                if (!DoQuick(action, about) && !DoGroups(action, about)) DoChats(action, about);
                break;
        }
        Show();
    }

    private SettingsDialog Settings() => new(computer.Bubbles, computer.Light, computer.PressTwice);

    private bool OnDevicePage => step is null && dialog is null && screen == Screen.Device;

    public void SetTyping(bool now)
    {
        if (typing == now) return;
        typing = now;
        Show();
    }

    // ------------------------------------------------------------------ finding and pairing

    private void StartFinding()
    {
        step = SetupStep.Find;
        chosen = null;
        nearby.Clear();
        found.Clear();
        findingSince = Now;
        finding = CancellationTokenSource.CreateLinkedTokenSource(closing.Token);
        findTask = FindAsync(finding.Token);
    }

    private async Task StopFindingAsync()
    {
        finding?.Cancel();
        finding = null;
        await findTask;
    }

    private async Task FindAsync(CancellationToken cancel)
    {
        while (!cancel.IsCancellationRequested)
        {
            try
            {
                var scan = computer.ScanAsync(b => Dispatcher.UIThread.Post(() => { if (!cancel.IsCancellationRequested) Found(b); }), cancel);
                if (await Task.WhenAny(scan, Task.Delay(TimeSpan.FromSeconds(1))) != scan && bluetoothOff)
                {
                    bluetoothOff = false;
                    notice = "";
                }
                await scan;
            }
            catch (BoardException e)
            {
                log.Write("scan_failed");
                bluetoothOff = true;
                notice = e.Message;
                Show();
            }
            catch (OperationCanceledException)
            {
                return;
            }
            try { await Task.Delay(times.ScanAgain, cancel); } catch (OperationCanceledException) { }
        }
    }

    private void Found(FoundBoard b)
    {
        if (!b.Pairable || b.Code is null)
        {
            Drop(b.Address); // it got an owner
            return;
        }
        var isNew = false;
        if (!found.TryGetValue(b.Address, out var known))
        {
            known.Row = new NearbyDevice(b.Code, "", "", "", []) { Address = b.Address };
            nearby.Add(known.Row);
            isNew = true;
        }
        found[b.Address] = (known.Row, Now);
        known.Row.Set(b.Code, Words.Distance(b.Signal), Words.Dbm(b.Signal), "just now", [Math.Clamp((b.Signal + 100) / 60.0, 0, 1)]);
        if (isNew) Show();
    }

    private void Drop(BoardAddress address)
    {
        if (found.Remove(address, out var gone)) nearby.Remove(gone.Row);
    }

    private async Task PairAsync(NearbyDevice device)
    {
        step = SetupStep.Pair;
        chosen = device;
        notice = "";
        Show();
        using var stop = pairing = CancellationTokenSource.CreateLinkedTokenSource(closing.Token);
        try
        {
            await StopFindingAsync();
            log.Write("pair_start");
            await computer.PairAsync(device.Address, AskDigits, stop.Token);
            log.Write("pair_done");
            var paired = new SavedBoard(device.Address.Value, device.Address.Random, device.Code);
            computer.Boards.Save(paired);
            board = paired;
        }
        catch (Exception e) when (e is BoardException or OperationCanceledException or IOException)
        {
            log.Write("pair_failed", stop.IsCancellationRequested ? "cancelled" : "");
            if (!stop.IsCancellationRequested) notice = e.Message;
            if (!closing.IsCancellationRequested) StartFinding();
            return;
        }
        finally
        {
            digitsAsked = null;
            digits.Text = "";
            pairing = null;
        }
        StartConnecting();
    }

    private Task<string?> AskDigits()
    {
        var asked = new TaskCompletionSource<string?>(TaskCreationOptions.RunContinuationsAsynchronously);
        Dispatcher.UIThread.Post(() =>
        {
            if (pairing is null or { IsCancellationRequested: true }) { asked.TrySetResult(null); return; }
            digits.Text = "";
            digitsAsked = asked;
            Show();
        });
        return asked.Task;
    }

    private void SendDigits()
    {
        var typed = digits.Text.Replace(" ", "");
        if (typed.Length != 6 || !typed.All(char.IsAsciiDigit))
        {
            notice = "The code is six digits.";
            return;
        }
        notice = "";
        digitsAsked!.TrySetResult(typed);
        digitsAsked = null;
        digits.Text = "";
    }

    private void CancelPairing()
    {
        pairing!.Cancel();
        digitsAsked?.TrySetResult(null);
    }

    // ------------------------------------------------------------------ the connection

    private void StartConnecting()
    {
        readings = new();
        readAt = TimeSpan.MinValue;
        savedName = region = null;
        connecting = CancellationTokenSource.CreateLinkedTokenSource(closing.Token);
        connectTask = ConnectAsync(board!, connecting.Token);
    }

    /// <summary>Tries until the device answers. A device that belongs to someone else, or a lost pairing, is not tried again.</summary>
    private async Task ConnectAsync(SavedBoard to, CancellationToken cancel)
    {
        while (!cancel.IsCancellationRequested)
        {
            var next = new BoardSession(computer.LinkTo(to.BoardAddress), log, times.Session);
            next.StateChanged += state => Dispatcher.UIThread.Post(() => { if (session == next) LinkChanged(state); });
            session = next;
            Show();
            try
            {
                await next.ConnectAsync(cancel);
                return; // the session keeps the connection from here
            }
            catch (OperationCanceledException)
            {
                return;
            }
            catch (BoardException e)
            {
                notice = e.Message;
                if (e.IsFinal)
                {
                    LeaveSetup();
                    Show();
                    return;
                }
            }
            catch (Exception e)
            {
                log.Write("connect_error", e.GetType().Name);
                notice = "The Bluetooth connection failed.";
            }
            await next.DisposeAsync();
            session = null;
            Show();
            try { await Task.Delay(times.TryAgain, cancel); } catch (OperationCanceledException) { }
        }
    }

    private void LinkChanged(ConnectionState state)
    {
        if (state == ConnectionState.Connected)
        {
            notice = "";
            connectedAt = Now;
            savedName = region = null; // read again: the device may have been reset meanwhile
            readAt = TimeSpan.MinValue;
            chats.LinkChanged();
            groups.LinkChanged();
            Read();
            Round();
        }
        else if (state is ConnectionState.Refused or ConnectionState.PairingLost)
        {
            notice = state == ConnectionState.Refused ? "Your device did not accept this computer."
                : "This computer and your device are no longer paired. Forget the device here, then set it up again.";
            LeaveSetup();
        }
        Show();
    }

    /// <summary>To the Device page, where the device can be forgotten.</summary>
    private void LeaveSetup()
    {
        if (step is null) return;
        step = null;
        screen = Screen.Device;
    }

    private async Task DisconnectAsync()
    {
        joining?.Cancel();
        connecting?.Cancel();
        connecting = null;
        var last = session;
        session = null;
        if (last is not null) await last.DisposeAsync();
        await connectTask;
    }

    // ------------------------------------------------------------------ reading

    private async Task TickAsync()
    {
        while (!closing.IsCancellationRequested)
        {
            try { await Task.Delay(times.Tick, closing.Token); } catch (OperationCanceledException) { return; }
            foreach (var (address, (row, at)) in found.ToList())
            {
                if (Now - at > times.Gone && row != chosen) Drop(address);
                else row.Seen = Words.Ago(Now - at);
            }
            Read();
            Round();
            Show();
        }
    }

    /// <summary>Asks the device for what is due. Only one reading runs at a time.</summary>
    private void Read()
    {
        var every = savedName is null || screen == Screen.Device && step is null ? times.ReadShown : times.ReadHidden;
        if (reading || saving || Link != ConnectionState.Connected || readAt != TimeSpan.MinValue && Now - readAt < every) return;
        Run(async () =>
        {
            var from = session!;
            reading = true;
            try
            {
                if (savedName is null || region is null) await ReadSettingsAsync(from);
                var values = await from.ParametersAsync();
                if (from != session) return;
                readAt = Now;
                if (values is not null) readings.Add(values, Now);
            }
            catch (BoardException e) when (e.Problem is BoardProblem.Link or BoardProblem.NoAnswer or BoardProblem.Busy or BoardProblem.NotSupported)
            {
                // The next reading is a moment away, and a lost link is shown by itself.
                log.Write("read_failed", e.ForLog);
                readAt = Now;
            }
            finally
            {
                reading = false;
            }
        });
    }

    /// <summary>What is still missing on the device decides where setup goes on, also after a restart of the app.</summary>
    private async Task ReadSettingsAsync(BoardSession from)
    {
        var asked = saves;
        var saved = (await from.NameAsync()).Name;
        string area;
        var needsRegion = false;
        try
        {
            var r = await from.RegionAsync();
            needsRegion = r.Selection == 0;
            area = needsRegion ? "Not chosen yet" : r.Label ?? "Unknown";
        }
        catch (BoardException e) when (e.Problem == BoardProblem.NotSupported)
        {
            area = Words.None;
        }
        if (from != session || asked != saves) return; // a save in between read them itself
        (savedName, region) = (saved, area);
        var before = step;
        step = saved.Length == 0 ? SetupStep.Name : needsRegion ? SetupStep.Region : null;
        if (step == SetupStep.Name && before != SetupStep.Name) name.Text = "";
        if (before is not null && step is null) screen = Screen.Messages;
    }

    // ------------------------------------------------------------------ changes on the device

    private async Task SaveNameAsync()
    {
        var wanted = name.Text.Trim();
        await SaveAsync(async to =>
        {
            await to.SetPersonNameAsync(wanted);
            board = board! with { Name = wanted };
            computer.Boards.Save(board);
            dialog = null;
            await ReadSettingsAsync(to);
        });
    }

    private Task SaveRegionAsync() => SaveAsync(async to =>
    {
        await to.SetRegionUs915Async();
        await ReadSettingsAsync(to);
    });

    private async Task SaveAsync(Func<BoardSession, Task> save)
    {
        if (saving) return;
        if (session is not { } to || Link != ConnectionState.Connected)
        {
            notice = "Your device is not connected.";
            return;
        }
        saving = true;
        saves++;
        notice = "";
        Show();
        try { await save(to); }
        finally { saving = false; }
    }

    private async Task ForgetAsync()
    {
        dialog = null;
        var gone = board!;
        await DisconnectAsync();
        Show();
        try
        {
            await computer.UnpairAsync(gone.BoardAddress, closing.Token);
        }
        catch (BoardException)
        {
            StartConnecting();
            throw;
        }
        computer.Boards.Forget(gone.BoardAddress);
        log.Write("forgotten");
        board = null;
        notice = "";
        StartFinding();
    }

    // ------------------------------------------------------------------ showing

    /// <summary>Runs something the person started; a failure becomes words at the bottom of the window.</summary>
    private async void Run(Func<Task> work)
    {
        try
        {
            await work();
        }
        catch (OperationCanceledException)
        {
            // Closing.
        }
        catch (BoardException e)
        {
            notice = e.Message;
        }
        catch (Exception e)
        {
            log.Write("error", e.GetType().Name);
            notice = $"Something went wrong in the app ({e.GetType().Name}).";
        }
        Show();
    }

    private void Show()
    {
        if (closing.IsCancellationRequested) return;
        var link = Link;
        SeeChat();
        dialog = Fresh(dialog);
        object page = step is { } at ? Setup(at) : screen switch
        {
            Screen.Messages => Messages(link),
            Screen.Contacts => Contacts(),
            _ => Device(link),
        };
        CheckPress();
        var firmware = readings.Last?.FirmwareVersion;
        var assistance = step is null ? Book.Assistance : null;
        Shell = new ShellModel(page, step is null ? savedName ?? board?.Name ?? "" : "", "", firmware is null ? "" : $"Firmware {firmware}",
            Words.Link(link), link == ConnectionState.Connected, LastMessage(), dialog, typing) 
        {
            Notice = notice, Light = computer.Light, Bubbles = computer.Bubbles,
            Assistance = assistance is null ? "" : Book.Group(assistance)?.Title ?? Name(assistance),
        };
        Changed?.Invoke(Shell);
    }

    private SetupPage Setup(SetupStep at)
    {
        string[] names = ["1 Find", "2 Pair", "3 Name", "4 Region", "5 Ready"];
        return new SetupPage([.. names.Select((n, i) => new State(n, i == (int)at))], (int)at / 5.0,
            at > SetupStep.Pair ? [] :
            [
                new("Bluetooth", bluetoothOff ? "Off" : "On", "this computer"),
                new("Devices found", $"{nearby.Count}", "ready to pair"),
                new("Searching for", finding is null ? "Stopped" : Words.Duration(Now - findingSince), finding is null ? "while pairing" : "new ones show up below"),
                new("App version", Version, "MeshTrail for Windows"),
            ], nearby, at == SetupStep.Pair ? chosen?.Code : null, digits)
        {
            Step = at, Name = name, Saving = saving, AskDigits = digitsAsked is not null,
            // Between the digits and the first answer of the device.
            Waiting = at != SetupStep.Pair || digitsAsked is not null ? "" : board is null ? "Wait a moment…" : "Connecting to your device…",
        };
    }

    private DevicePage Device(ConnectionState link)
    {
        var p = readings.Last;
        var sinceRead = readAt == TimeSpan.MinValue ? TimeSpan.Zero : Now - readAt;
        ConnectionState[] states = [ConnectionState.Connected, ConnectionState.Connecting, ConnectionState.Reconnecting, ConnectionState.Disconnected];
        return new DevicePage([.. states.Select(s => new State(Words.Link(s), Words.Link(s) == Words.Link(link)))],
            readings.Cards(Now, sinceRead, MessagesToday()),
            [
                // Always there, so the buttons below don't move when the answer comes.
                chats.Listed ? new Fill("Chats", $"{PlacesUsed} of {DirectCommand.Conversations}", [(double)PlacesUsed / DirectCommand.Conversations])
                    : new Fill("Chats", Words.None, [0]),
                groups.Listed ? new Fill("Groups", $"{GroupsUsed} of {GroupCommand.Groups}", [(double)GroupsUsed / GroupCommand.Groups])
                    : new Fill("Groups", Words.None, [0]),
                .. p?.Storage is { } s ? [new Fill("Storage", $"{Words.Count(s.Used)} of {Words.Count(s.Total)}", [(double)s.Used / s.Total])] : Array.Empty<Fill>(),
            ],
            [
                new("Your name", savedName is null or "" ? Words.None : savedName),
                new("Radio region", region ?? Words.None),
                new("Running for", p is null ? Words.None : Words.Duration(p.Uptime + sinceRead)),
                new("Last restart", Words.Restart(p?.LastRestart)),
                new("Connected for", link == ConnectionState.Connected ? Words.Duration(Now - connectedAt) : "Not connected"),
                new("Readings", p is null ? Words.None : Words.Ago(sinceRead)),
                new("App version", Version),
                new("Works together", session?.Compatibility is null ? Words.None : session.UpdateText ?? "Yes"),
            ], RecentlySent()) { More = readings.More, Firmware = p?.FirmwareVersion ?? Words.None };
    }

    /// <summary>Closes the link to the board properly, so it is free at once.</summary>
    public async ValueTask DisposeAsync()
    {
        if (closing.IsCancellationRequested) return;
        await closing.CancelAsync();
        digitsAsked?.TrySetResult(null);
        await DisconnectAsync();
        await findTask;
        await CloseChatsAsync();
        log.Write("app_end");
    }
}
