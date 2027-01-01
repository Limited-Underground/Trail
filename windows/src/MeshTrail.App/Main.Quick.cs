using System.Collections.ObjectModel;
using Avalonia.Threading;
using MeshTrail.App.Views;
using MeshTrail.Core.Chats;
using MeshTrail.Core.Connection;

namespace MeshTrail.App;

/// <summary>Quick messages: the buttons above the message box, and the editor for the person's own ones.</summary>
public sealed partial class Main
{
    private readonly UrgentQuick help = new(Urgent.Text);
    private readonly UrgentPress press = new((timings ?? new()).UrgentHold, (timings ?? new()).UrgentPause, (timings ?? new()).UrgentArmed);
    /// <summary>Where the red button was pressed. Anywhere else the press counts no more.</summary>
    private (string Chat, bool InFront, bool Twice)? pressedIn;
    private TimeSpan? notSentAt;
    private bool pressSent;
    private bool following;
    private readonly ObservableCollection<QuickButton> quick = [];
    private readonly ObservableCollection<OwnQuick> ownQuick = [];
    private readonly Field newQuick = new();
    private readonly Field changedQuick = new();
    private string? editingQuick;

    /// <summary>False when the action is not about quick messages.</summary>
    private bool DoQuick(string action, object? about)
    {
        switch (action)
        {
            case "quick" when OnMessages && about is QuickButton { On: true } button and not UrgentQuick:
                Try(() => SendQuick(button.Text));
                return true;
            case "edit-quick-messages" when OnMessages:
                (editingQuick, notice) = (null, "");
                dialog = Quick();
                return true;
            case "save-quick" when dialog is QuickMessagesDialog { CanSave: true }:
                Try(() =>
                {
                    Keep((editingQuick is { } old ? QuickMessages.Edit(Book.Quick, old, changedQuick.Text) : QuickMessages.Add(Book.Quick, newQuick.Text))!);
                    if (editingQuick is null) newQuick.Text = "";
                    editingQuick = null;
                });
                return true;
            case "quick-edit" when dialog is QuickMessagesDialog { Editing: false } && about is OwnQuick row:
                editingQuick = changedQuick.Text = row.Text;
                return true;
            case "quick-up" or "quick-down" when dialog is QuickMessagesDialog { Editing: false } && about is OwnQuick row:
                Try(() => Keep(QuickMessages.Move(Book.Quick, row.Text, action == "quick-up" ? -1 : 1)));
                return true;
            case "quick-remove" when dialog is QuickMessagesDialog { Editing: false } && about is OwnQuick row:
                Try(() => Keep(QuickMessages.Remove(Book.Quick, row.Text)));
                return true;
            case "cancel" when dialog is QuickMessagesDialog { Editing: true }:
                editingQuick = null;
                return true;
            default:
                return false;
        }
    }

    /// <summary>The red button was pressed or let go. True when "Need assistance" went with this press.</summary>
    public bool PressUrgent(UrgentStep what)
    {
        if (what is UrgentStep.Start or UrgentStep.Invoke)
        {
            pressSent = false;
            if (PressPlace is not { } here) return false;
            (pressedIn, notSentAt) = (here, null);
        }
        var held = press.Holding;
        switch (what)
        {
            case UrgentStep.Start: press.Start(Now, !computer.PressTwice); break;
            case UrgentStep.Leave: press.Leave(); break;
            case UrgentStep.End when press.End(Now):
            case UrgentStep.Invoke when press.Invoke(Now):
                SendUrgent();
                break;
        }
        if (held && !press.Holding) notSentAt = Now;
        ShowPress();
        FollowPress();
        return pressSent;
    }

    private (string Chat, bool InFront, bool Twice)? PressPlace => OnMessages && help.On ? (openChat, inFront, computer.PressTwice) : null;

    private void SendUrgent()
    {
        pressSent = true;
        Try(() => SendQuick(Urgent.Text));
    }

    /// <summary>After everything that changes what is shown.</summary>
    private void CheckPress()
    {
        if (pressedIn is not null && PressPlace != pressedIn)
        {
            // Back in the same chat it says so; in another one it would be about nothing.
            notSentAt = (press.Armed || press.Holding) && pressedIn.Value.Chat == openChat ? Now : null;
            pressedIn = null;
            press.Reset();
        }
        ShowPress();
    }

    private async void FollowPress()
    {
        if (following) return;
        following = true;
        while ((press.Holding || press.Armed || notSentAt is not null) && !closing.IsCancellationRequested)
        {
            await Task.Delay(press.Holding ? 30 : 50);
            // A button that was let go while the app was busy is let go first.
            await Dispatcher.UIThread.InvokeAsync(() => { }, DispatcherPriority.Background);
            var armed = press.Armed;
            if (press.Passed(Now)) SendUrgent();
            if (armed && !press.Armed) notSentAt = Now;
            if (notSentAt is { } at && Now - at >= times.UrgentArmed) notSentAt = null;
            ShowPress();
        }
        following = false;
    }

    private void ShowPress()
    {
        var twice = computer.PressTwice;
        help.Show(press.Armed, press.Holding ? press.Part(Now) : press.Armed ? 0 : 1,
            press.Holding ? "Keep holding to send." :
            press.Armed ? "Nothing is sent yet." :
            notSentAt is not null ? twice ? "Not sent." : "Not sent. Hold it until it's red." :
            twice ? "Press it twice to send." : "Hold it to send.");
    }

    /// <summary>Goes like a written one; what stands in the message box stays there.</summary>
    /// <param name="written">Done before it is saved and goes.</param>
    private void SendQuick(string text, Action? written = null)
    {
        notice = "";
        if (OpenGroup is { } group) groups.Write(group, text);
        else if (Open is { } chat) chats.Write(chat, text);
        written?.Invoke();
        Save();
        Round();
    }

    /// <summary>When it can't be saved, the list and what was typed stay as they were.</summary>
    private void Keep(List<QuickMessage> now)
    {
        var before = Book.Quick;
        Book.Quick = now;
        notice = "";
        try
        {
            Save();
        }
        catch (BoardException)
        {
            Book.Quick = before;
            throw;
        }
    }

    /// <param name="ready">A message can be written now.</param>
    /// <param name="waits">An ordinary one would be queued.</param>
    private MessagesPage WithQuick(MessagesPage page, bool ready, bool full, bool waits)
    {
        var texts = QuickMessages.All(Book.Quick);
        if (!texts.SequenceEqual(quick.Select(q => q.Text)))
        {
            quick.Clear();
            foreach (var text in texts) quick.Add(new(text));
        }
        foreach (var q in quick) q.Set(ready && (!full || Calls.Rank(q.Text) < 2), waits);
        help.Set(ready, false);
        return page with { Help = help, Quick = quick };
    }

    private QuickMessagesDialog Quick()
    {
        var own = Book.Quick;
        Sync(ownQuick, [.. own.Select((m, i) => new OwnQuick(m.Text, i > 0, i < own.Count - 1, editingQuick is null))]);
        var typed = editingQuick is null ? newQuick : changedQuick;
        var fits = (editingQuick is { } old ? QuickMessages.Edit(own, old, typed.Text) : QuickMessages.Add(own, typed.Text)) is not null;
        return new QuickMessagesDialog(ownQuick, typed, editingQuick is not null, fits,
            typed.Text.Length > 0 && !fits && own.Count < QuickMessages.MostOwn + (editingQuick is null ? 0 : 1)
                ? $"Enter a different message. Up to {QuickMessages.MostBytes} characters; accented letters and emoji take more than one."
                : $"{ChatClient.Size(typed.Text)} of {QuickMessages.MostBytes} · {own.Count} of {QuickMessages.MostOwn} custom messages");
    }
}
