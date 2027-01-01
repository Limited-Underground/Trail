using System.Collections.ObjectModel;
using MeshTrail.App.Views;
using MeshTrail.Core.Chats;
using MeshTrail.Core.Connection;

namespace MeshTrail.App;

/// <summary>Quick messages: the buttons above the message box, and the editor for the person's own ones.</summary>
public sealed partial class Main
{
    private readonly QuickButton help = new(Urgent.Text);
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
            case "quick" when OnMessages && about is QuickButton { On: true } button:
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

    /// <summary>Goes like a written one; what stands in the message box stays there.</summary>
    private void SendQuick(string text)
    {
        notice = "";
        if (OpenGroup is { } group) groups.Write(group, text);
        else if (Open is { } chat) chats.Write(chat, text);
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
    private MessagesPage WithQuick(MessagesPage page, bool ready, bool full, bool waits, Func<string, string?> refusal)
    {
        var texts = QuickMessages.All(Book.Quick);
        if (!texts.SequenceEqual(quick.Select(q => q.Text)))
        {
            quick.Clear();
            foreach (var text in texts) quick.Add(new(text));
        }
        foreach (var q in quick) q.Set(ready && !full && refusal(q.Text) is null, waits);
        help.Set(ready, false);
        return page with { Help = help, Quick = quick };
    }

    private QuickMessagesDialog Quick()
    {
        var own = Book.Quick;
        Sync(ownQuick, [.. own.Select((m, i) => new OwnQuick(m.Text, i > 0, i < own.Count - 1, editingQuick is null)
        {
            // A group message has the least room.
            Remark = ChatClient.Refusal(m.Text) ?? (GroupClient.Refusal(m.Text) is null ? "" : "Too long for groups."),
        })]);
        var typed = editingQuick is null ? newQuick : changedQuick;
        var fits = (editingQuick is { } old ? QuickMessages.Edit(own, old, typed.Text) : QuickMessages.Add(own, typed.Text)) is not null;
        return new QuickMessagesDialog(ownQuick, typed, editingQuick is not null, fits,
            typed.Text.Length > 0 && !fits && own.Count < QuickMessages.MostOwn + (editingQuick is null ? 0 : 1)
                ? $"Enter a different message with 1–{QuickMessages.MostChars} characters of plain text."
                : $"{typed.Text.Length}/{QuickMessages.MostChars} · {own.Count}/{QuickMessages.MostOwn} custom messages");
    }
}
