using System.Globalization;
using OpenTrail.Simulator.Core;

namespace OpenTrail.Simulator;

// The line shown under a message in a Console conversation. It repeats only
// what the Tracker reported through ConsoleConversationClient; nothing is guessed.
internal static class ConsoleDeliveryText
{
    internal static string For(ConsoleGroupEntry entry)
    {
        if (!entry.Outgoing) return Received(entry.Conflict, entry.MissingBefore);
        var c = entry.Counts;
        return entry.State switch
        {
            ConsoleSendState.Waiting => ConsoleSampleStrings.DeliverySending,
            ConsoleSendState.Sent when c is not null =>
                Format(ConsoleSampleStrings.DeliverySentGroupFormat, c.Total, c.Delivered) + NotReachable(c.NoPair),
            ConsoleSendState.Delivered when c is not null =>
                Format(ConsoleSampleStrings.DeliveryAllFormat, c.Total) + NotReachable(c.NoPair),
            ConsoleSendState.Partial when c is not null =>
                Format(ConsoleSampleStrings.DeliveryPartialFormat, c.Delivered, c.Total) + NotReachable(c.NoPair),
            ConsoleSendState.Failed when c is { Total: 0 } => ConsoleSampleStrings.DeliveryNobodyReachable,
            ConsoleSendState.Failed => ConsoleSampleStrings.DeliveryFailed,
            ConsoleSendState.Refused => Format(ConsoleSampleStrings.DeliveryRefusedFormat, entry.Refusal switch
            {
                GroupStatus.Missing => ConsoleSampleStrings.ReasonMissingGroup,
                GroupStatus.Stale => ConsoleSampleStrings.ReasonStaleGroup,
                GroupStatus.Refused => ConsoleSampleStrings.ReasonRefused,
                _ => ConsoleSampleStrings.ReasonUnavailable,
            }),
            _ => ConsoleSampleStrings.DeliveryUnknown,
        };
    }

    internal static string For(ConsoleDirectEntry entry)
    {
        if (!entry.Outgoing) return string.Empty;
        return entry.State switch
        {
            ConsoleSendState.Waiting => ConsoleSampleStrings.DeliverySending,
            ConsoleSendState.Sent => ConsoleSampleStrings.DeliverySentDirect,
            ConsoleSendState.Delivered => ConsoleSampleStrings.DeliveryDelivered,
            ConsoleSendState.Failed => ConsoleSampleStrings.DeliveryFailed,
            ConsoleSendState.Refused => Format(ConsoleSampleStrings.DeliveryRefusedFormat, entry.Refusal switch
            {
                DirectStatus.Busy => ConsoleSampleStrings.ReasonBusy,
                DirectStatus.Refused => ConsoleSampleStrings.ReasonRefused,
                DirectStatus.Blocked => ConsoleSampleStrings.ReasonBlocked,
                DirectStatus.Full => ConsoleSampleStrings.ReasonFull,
                DirectStatus.Expired => ConsoleSampleStrings.ReasonExpired,
                DirectStatus.Stale => ConsoleSampleStrings.ReasonStaleDirect,
                _ => ConsoleSampleStrings.ReasonUnavailable,
            }),
            _ => ConsoleSampleStrings.DeliveryUnknown,
        };
    }

    private static string Received(bool conflict, byte missingBefore)
    {
        var parts = new List<string>(2);
        if (missingBefore != 0) parts.Add(Format(ConsoleSampleStrings.ReceivedMissingFormat, missingBefore));
        if (conflict) parts.Add(ConsoleSampleStrings.ReceivedConflict);
        return string.Join(" ", parts);
    }

    private static string NotReachable(byte noPair) =>
        noPair == 0 ? string.Empty : Format(ConsoleSampleStrings.DeliveryNotReachableFormat, noPair);

    private static string Format(string format, params object[] values) =>
        string.Format(CultureInfo.CurrentCulture, format, values);
}

// What the sample screens show under a sample reply: the same wording a real
// Tracker answer would produce.
internal static class ConsoleSampleDelivery
{
    internal static string Group => ConsoleDeliveryText.For(new ConsoleGroupEntry(0, true, string.Empty, 1,
        ConsoleSendState.Sent, new GroupDelivery(1, 1, 3, 2, 0, 1)));

    internal static string Direct => ConsoleDeliveryText.For(new ConsoleDirectEntry(0, true, string.Empty, 1, 1,
        ConsoleSendState.Delivered));
}
