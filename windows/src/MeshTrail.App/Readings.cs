using MeshTrail.App.Views;
using MeshTrail.Core.Protocol;

namespace MeshTrail.App;

/// <summary>
/// The device's readings, and what they were over the last 20 minutes: 40 bars of 30 seconds. The history is only in
/// memory and starts empty. A bar without a reading stays flat.
/// </summary>
public sealed class Readings
{
    public const int Bars = 40;
    public static readonly TimeSpan BarTime = TimeSpan.FromSeconds(30);

    private readonly List<(long Slot, DeviceParameters Value)> history = [];

    public DeviceParameters? Last { get; private set; }

    /// <param name="at">Time on a clock that only goes forward.</param>
    public void Add(DeviceParameters value, TimeSpan at)
    {
        var slot = at.Ticks / BarTime.Ticks;
        if (history.Count > 0 && history[^1].Slot == slot) history.RemoveAt(history.Count - 1);
        history.Add((slot, value));
        // One more than is shown: a count needs the reading before it.
        history.RemoveAll(h => h.Slot < slot - Bars);
        Last = value;
    }

    /// <param name="messages">The last card: it is about the messages, not the device.</param>
    public IReadOnlyList<Card> Cards(TimeSpan now, TimeSpan sinceRead, Card messages)
    {
        var p = Last;
        string heard = p?.Packet is { } packet ? $"last packet {Words.Ago(packet.Age + sinceRead)}" : "no packet yet";
        var most = history.Max(h => h.Value.Memory?.Now) ?? 1;
        return
        [
            new("Battery", p?.BatteryPercent is { } percent ? $"{percent} %" : Words.None,
                p?.BatteryMillivolts is { } mv ? $"{Words.Volts(mv)} · {Words.Power(p.Source)}" : Words.Power(p?.Source), Levels(h => h.BatteryPercent / 100.0)),
            new("GPS", p?.Satellites is { } n ? $"{n} satellites" : Words.None, Words.Gps(p?.Gnss), Levels(h => h.Satellites / 12.0)),
            new("Signal at the device", p?.Packet is { } s ? Words.Dbm(s.SignalDbm) : Words.None, heard, Levels(h => (h.Packet?.SignalDbm + 130) / 100.0)),
            new("Signal-to-noise ratio", p?.Packet is { } q ? Words.Noise(q.NoiseQuarterDb) : Words.None, heard,
                Levels(h => (h.Packet?.NoiseQuarterDb / 4.0 + 20) / 35.0)),
            new("Radio sent", Words.Count(p?.Radio?.Sent), p?.Radio is { } r ? $"{Words.Count(r.NotSentBusy)} not sent, channel busy" : "", Changes(h => h.Radio?.Sent)),
            new("Radio received", Words.Count(p?.Radio?.Received), p?.Radio is { } t ? $"{Words.Count(t.ReceiveErrors)} receive errors" : "", Changes(h => h.Radio?.Received)),
            new("Free memory", Words.Bytes(p?.Memory?.Now), p?.Memory is { } m ? $"lowest {Words.Bytes(m.Lowest)}" : "", Levels(h => h.Memory?.Now * 0.8 / most)),
            messages,
        ];

        double[] Levels(Func<DeviceParameters, double?> level)
        {
            var bars = new double[Bars];
            foreach (var (slot, value) in history)
                if (Bar(slot) is var i and >= 0) bars[i] = Math.Clamp(level(value) ?? 0, 0, 1);
            return bars;
        }

        // How much a count grew in each bar.
        double[] Changes(Func<DeviceParameters, uint?> count)
        {
            var bars = new double[Bars];
            foreach (var (before, after) in history.Zip(history.Skip(1)))
            {
                if (Bar(after.Slot) is not (var i and >= 0) || count(after.Value) is not { } to || count(before.Value) is not { } from) continue;
                // After a restart the board counts from zero again.
                bars[i] = after.Value.Uptime < before.Value.Uptime ? to : unchecked(to - from);
            }
            var highest = bars.Max();
            return highest == 0 ? bars : [.. bars.Select(b => b / highest)];
        }

        int Bar(long slot) => (int)(Bars - 1 - (now.Ticks / BarTime.Ticks - slot));
    }

    public IReadOnlyList<Fact> More => Last is not { } p ? [] :
    [
        new("Frequency", p.Packet is { } packet ? Words.Megahertz(packet.FrequencyHz) : Words.None),
        new("Waits for a clear channel", Words.Count(p.ChannelWaits)),
        new("Send attempts", Words.Count(p.Radio?.SendAttempts)),
        new("Send refused", Words.Count(p.Radio?.SendRefused)),
        new("Not sent, dropped before sending", Words.Count(p.Radio?.NotSentDropped)),
        new("Received but dropped", Words.Count(p.Radio?.ReceivedDropped)),
        new("Main task stack headroom", Words.Bytes(p.MainStackFree)),
        new("Bluetooth task stack headroom", Words.Bytes(p.BluetoothStackFree)),
        new("Firmware version", p.FirmwareVersion ?? Words.None),
        new("Release number", Words.Count(p.FirmwareGeneration)),
    ];
}
