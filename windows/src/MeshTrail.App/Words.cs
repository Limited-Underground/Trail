using System.Globalization;
using MeshTrail.App.Views;
using MeshTrail.Core.Chats;
using MeshTrail.Core.Connection;
using MeshTrail.Core.Protocol;

namespace MeshTrail.App;

/// <summary>The Android app's words and units for a device's readings (V1Diagnostics.kt).</summary>
public static class Words
{
    public const string None = "Not available";

    public static string Link(ConnectionState state) => state switch
    {
        ConnectionState.Connected => "Connected",
        ConnectionState.Connecting => "Connecting",
        ConnectionState.Reconnecting => "Reconnecting",
        _ => "Not connected",
    };

    public static string Dbm(int value) => $"{value} dBm";

    /// <summary>The board reports it in quarter decibels.</summary>
    public static string Noise(int quarters) => (quarters / 4.0).ToString("0.##", CultureInfo.InvariantCulture) + " dB";

    public static string Megahertz(uint hertz) => (hertz / 1_000_000.0).ToString("0.000", CultureInfo.InvariantCulture) + " MHz";
    public static string Volts(int millivolts) => (millivolts / 1000.0).ToString("0.00", CultureInfo.InvariantCulture) + " V";
    public static string Count(uint? value) => value?.ToString("N0", CultureInfo.InvariantCulture) ?? None;
    public static string Bytes(uint? value) => value is null ? None : $"{Count(value)} bytes";

    public static string Ago(TimeSpan age) => (long)age.TotalSeconds switch
    {
        < 1 => "just now",
        < 60 and var s => $"{s} s ago",
        < 3600 and var s => $"{s / 60} min ago",
        < 86_400 and var s => $"{s / 3600} h ago",
        >= uint.MaxValue / 1000 => "more than 49 days ago",
        var s => $"{s / 86_400} days ago",
    };

    public static string Duration(TimeSpan time) => (long)time.TotalSeconds switch
    {
        < 60 and var s => $"{s} s",
        < 3600 and var s => $"{s / 60} min {s % 60} s",
        < 86_400 and var s => $"{s / 3600} h {s % 3600 / 60} min",
        var s => $"{s / 86_400} days {s % 86_400 / 3600} h",
    };

    public static string Power(PowerSource? source) => source switch
    {
        PowerSource.BatteryOnly => "Battery",
        PowerSource.External => "External power",
        PowerSource.Charging => "Charging",
        PowerSource.Fault => "Fault",
        PowerSource.Unknown => "Unknown",
        _ => None,
    };

    public static string Gps(GnssFix? state) => state switch
    {
        GnssFix.Unavailable => "No GPS",
        GnssFix.Searching => "Searching",
        GnssFix.Fix => "Position fixed",
        GnssFix.Stale => "Position is old",
        GnssFix.Invalid => "Fault",
        GnssFix.Unknown => "Unknown",
        _ => None,
    };

    public static string Restart(ResetReason? reason) => reason switch
    {
        ResetReason.PowerOn => "Power on",
        ResetReason.External => "Reset button or pin",
        ResetReason.Software => "Software restart",
        ResetReason.Panic => "Crash",
        ResetReason.Watchdog => "Watchdog",
        ResetReason.DeepSleep => "Woke from deep sleep",
        ResetReason.Brownout => "Low voltage",
        ResetReason.Other => "Other",
        ResetReason.Unknown => "Unknown",
        _ => None,
    };

    /// <summary>Only a rough guide: walls and pockets change the signal too.</summary>
    public static string Distance(int signal) => signal >= -60 ? "very close" : signal >= -75 ? "close" : "further away";

    public static string Shown(Shown? shown) => shown switch
    {
        Core.Chats.Shown.Queued => Delivery.Queued,
        Core.Chats.Shown.Sending => Delivery.Sending,
        Core.Chats.Shown.Retrying => Delivery.Retrying,
        Core.Chats.Shown.WillRetry => Delivery.WillRetry,
        Core.Chats.Shown.Delivered => Delivery.Delivered,
        _ => "",
    };

    /// <summary>
    /// How far a group text got. Counted are members whose device has it; nobody says whether their phone does, so this
    /// never says Delivered.
    /// </summary>
    public static string Group(Group g, GroupText t, bool deviceOff)
    {
        if (!t.Mine) return "";
        var missing = t.Others - t.Reached;
        return t.Failure switch
        {
            GroupFailure.NobodyElse => "Not sent: there's no one else in this group",
            GroupFailure.NobodyConnected => "Not sent: no member is connected with your device yet",
            GroupFailure.Refused => "Not sent: your device refused this message.",
            GroupFailure.LeftGroup => "Not sent: you are no longer in this group.",
            GroupFailure.NotConfirmed => Delivery.NotConfirmed,
            GroupFailure.NotTaken => Delivery.NotTaken,
            _ when t is { Here: true, Declined: > 0 } => Delivery.NotTakenYet,
            _ when g.ShownAs(t, deviceOff) is { } shown => Shown(shown),
            _ when t.Reached == 0 => "Failed sending.",
            _ when missing == 0 => t.Others == 1 ? "Sent" : $"Sent to all {t.Others}",
            _ => $"Sent to {t.Reached} of {t.Others}. " + (!t.Final ? "Will retry." : t.Failed > 0 ? $"{missing} did not get it."
                : missing == 1 ? "1 wasn't connected yet." : $"{missing} weren't connected yet."),
        };
    }

    /// <summary>As Windows is set: a 12- or 24-hour clock.</summary>
    public static string Time(DateTimeOffset at) => at.ToString("t", CultureInfo.CurrentCulture);

    /// <summary>The time today, the day of the last week, else the date.</summary>
    public static string When(DateTimeOffset at, DateTimeOffset now) => (now.Date - at.Date).Days switch
    {
        0 => Time(at),
        > 0 and < 7 => at.ToString("ddd", CultureInfo.InvariantCulture),
        _ => Date(at),
    };

    public static string Date(DateTimeOffset at) => at.ToString("MMM d", CultureInfo.InvariantCulture);

    public static string Day(DateTimeOffset at, DateTimeOffset now) => (now.Date - at.Date).Days switch
    {
        0 => "Today",
        1 => "Yesterday",
        _ => at.ToString("dddd, MMM d", CultureInfo.InvariantCulture),
    };

    public static string Took(TimeSpan? time) => time is not { } t ? "" : t.TotalSeconds < 60 ? $"{Math.Max(1, (int)t.TotalSeconds)} s"
        : t.TotalMinutes < 60 ? $"{(int)t.TotalMinutes} min" : $"{(int)t.TotalHours} h";
}
