namespace MeshTrail.Core.Chats;

/// <summary>What the calls need to know of a text, in a chat or a group.</summary>
public interface ICallText
{
    string Text { get; }
    DateTimeOffset At { get; }
    bool Mine { get; }
    /// <summary>The person took this call off the top of its chat.</summary>
    bool Hidden { get; set; }
    /// <summary>The ready answer given to this call here.</summary>
    string? Answer { get; set; }
}

/// <summary>A "Need assistance" that is still open on this computer.</summary>
/// <param name="Texts">This call and the same person's earlier ones: hiding it hides them all.</param>
/// <param name="Own">This person asked.</param>
/// <param name="Answer">What was answered here; null when nothing was, or when it never left.</param>
/// <param name="Words">What was said after it and may be about it: who (null: here) and what. It changes nothing.</param>
/// <param name="SaysOk"><paramref name="Words"/> are the caller's own "I'm OK".</param>
public sealed record OpenCall(uint Id, IReadOnlyList<ICallText> Texts, string Name, DateTimeOffset At, bool Own,
    string? Answer, (string? Who, string Text)? Words, bool SaysOk)
{
    /// <summary>Somebody is on it from here.</summary>
    public bool Calm => Answer is Calls.OnMyWay or Calls.HelpComes;
    public void Hide()
    {
        foreach (var t in Texts) t.Hidden = true;
    }

    public void Give(string answer) => Texts[^1].Answer = answer;
    public override string ToString() => $"OpenCall(own={Own}, calm={Calm})";
}

/// <summary>
/// Which calls for assistance are open, with the Android app's rules and words (V1Calls.kt). Words never close or calm one: a
/// message can wait for hours while a call overtakes it, so an "I'm OK" from before an accident can arrive after the call.
/// Only the answer given here counts, and only here.
/// </summary>
public static class Calls
{
    public const string OnMyWay = "On my way";
    public const string HelpComes = "Help is on the way";
    public const string Ok = "I'm OK";
    public const string Mistake = "Sent by mistake. I'm OK.";
    public static IReadOnlyList<string> Answers { get; } = [OnMyWay, HelpComes, "I got your message", "Where are you?"];

    public static bool IsOk(string text) => text is Ok or Mistake;
    /// <summary>These go before the other waiting texts, behind "Need assistance".</summary>
    public static bool IsPrompt(string text) => IsOk(text) || Answers.Contains(text);
    public static int Rank(string text) => Urgent.Is(text) ? 0 : IsPrompt(text) ? 1 : 2;

    public static IReadOnlyList<OpenCall> Of(Chat chat, string name, DateTimeOffset since) =>
        chat.EndedHere ? [] : Of(chat.Texts, chat.Unread, _ => chat.Peer, _ => name, _ => true, t => t.Id, since);

    public static IReadOnlyList<OpenCall> Of(Group group, DateTimeOffset since) =>
        Of(group.Texts, group.Unread, t => t.Sender, group.NameOf, t => t.Failure is GroupFailure.None or GroupFailure.NotConfirmed, t => t.Id, since);

    /// <param name="texts">One chat, the oldest first.</param>
    /// <param name="goes">A text from here is on its way, waits for its turn, or arrived.</param>
    /// <param name="since">Calls from before this that were seen count as dealt with.</param>
    private static List<OpenCall> Of<T>(List<T> texts, int unread, Func<T, string> sender, Func<T, string> name, Func<T, bool> goes, Func<T, uint> id,
        DateTimeOffset since) where T : class, ICallText
    {
        if (!texts.Exists(t => Urgent.Is(t.Text) && !t.Hidden)) return [];
        var unseen = texts.Where(t => !t.Mine).TakeLast(unread).ToHashSet();
        string? From(T t) => t.Mine ? null : sender(t);
        List<T> After(T call) => texts[(texts.IndexOf(call) + 1)..];
        var calls = texts.Where(t => Urgent.Is(t.Text) && !t.Hidden && (t.At >= since || unseen.Contains(t))).GroupBy(t => From(t) ?? "")
            .Select(g => g.ToList()).Where(all => !all[^1].Mine || !After(all[^1]).Exists(t => t.Mine && goes(t) && IsOk(t.Text))).ToList();
        return [.. calls.Select(all =>
        {
            var call = all[^1];
            var later = After(call);
            var answer = call.Answer is { } given && later.Exists(t => t.Mine && goes(t) && t.Text == given) ? given : null;
            var okay = call.Mine ? null : later.FindLast(t => From(t) == From(call) && IsOk(t.Text));
            // With two calls open nobody can tell which one somebody else's words are about.
            var said = okay ?? later.FindLast(t => t.Mine ? !call.Mine && t.Text == answer
                : calls.Count == 1 && From(t) != From(call) && Answers.Contains(t.Text));
            return new OpenCall(id(call), all, call.Mine ? "" : name(call), call.At, call.Mine, answer,
                said is null ? null : (said.Mine ? null : name(said), said.Text), okay is not null);
        }).OrderBy(c => !c.Own).ThenBy(c => c.Calm).ThenBy(c => c.At)];
    }
}
