using MeshTrail.Core.Chats;
using Xunit;

namespace MeshTrail.Core.Tests;

/// <summary>Which calls for assistance are open on this computer: the Android app's rules (V1CallsTest.kt), in a group and in a chat.</summary>
public sealed class CallTests
{
    private readonly Group crew = new() { Id = 0x51, Name = "Ridge Crew" };
    private DateTimeOffset since;

    private GroupText Says(string? who, string text)
    {
        var n = (uint)crew.Texts.Count + 1;
        crew.Texts.Add(new() { Id = n, Sender = who ?? "", From = who ?? "", Mine = who is null, Text = text, At = DateTimeOffset.UnixEpoch.AddSeconds(n) });
        return crew.Texts[^1];
    }

    private IReadOnlyList<OpenCall> Open() => Calls.Of(crew, since);

    private GroupText Answer(string text)
    {
        Open().Last(c => !c.Own).Give(text);
        return Says(null, text);
    }

    [Fact]
    public void Words_never_close_or_calm_a_call()
    {
        Says("Megan", Urgent.Text);
        Says("Luke", Calls.OnMyWay);
        var call = Assert.Single(Open());
        Assert.Equal((("Luke", Calls.OnMyWay), false, false), (call.Words, call.Calm, call.SaysOk));
        foreach (var text in new[] { Calls.Ok, Calls.Mistake }) // also her own: it may be from before the call
        {
            Says("Megan", text);
            Says("Luke", "Where are you?");
            call = Assert.Single(Open());
            Assert.Equal((("Megan", text), false, true), (call.Words, call.Calm, call.SaysOk));
        }
    }

    [Fact]
    public void An_ordinary_text_or_an_earlier_one_is_no_answer()
    {
        Says("Luke", Calls.OnMyWay);
        Says("Megan", Urgent.Text);
        Says("Luke", "I'm okay");
        Assert.Null(Assert.Single(Open()).Words);
    }

    [Fact]
    public void The_answer_given_here_calms_it_only_when_it_was_for_the_call_and_goes()
    {
        Says("Megan", Urgent.Text);
        var typed = Says(null, Calls.OnMyWay);
        Assert.False(Assert.Single(Open()).Calm); // typed, not given as the answer
        crew.Texts.Remove(typed);
        Answer("Where are you?");
        Assert.Equal((false, (null, "Where are you?")), (Open()[0].Calm, Open()[0].Words));
        var sent = Answer(Calls.HelpComes);
        Assert.True(Open()[0].Calm);
        sent.Failure = GroupFailure.NotTaken; // nobody is on the way
        Assert.False(Open()[0].Calm);
        sent.Failure = GroupFailure.NotConfirmed; // it may be out
        Assert.True(Open()[0].Calm);
        crew.Texts.Remove(sent);
        Assert.False(Open()[0].Calm);
    }

    [Fact]
    public void A_second_call_of_the_same_person_is_red_again_and_hiding_hides_both()
    {
        Says("Megan", Urgent.Text);
        Answer(Calls.OnMyWay);
        Assert.True(Assert.Single(Open()).Calm);
        Says("Megan", Urgent.Text);
        var again = Assert.Single(Open());
        Assert.Equal((false, 2), (again.Calm, again.Texts.Count));
        again.Hide();
        Assert.Empty(Open());
        Says("Megan", Urgent.Text);
        Assert.Equal(4u, Assert.Single(Open()).Id);
    }

    [Fact]
    public void With_two_calls_open_somebody_elses_words_belong_to_neither()
    {
        Says("Megan", Urgent.Text);
        Says("Owen", Urgent.Text);
        Says("Luke", Calls.OnMyWay);
        Says("Owen", Calls.Ok);
        Assert.Equal([null, ("Owen", Calls.Ok)], Open().Select(c => c.Words));
        crew.Texts.Clear();
        Says(null, Urgent.Text); // your own call counts too
        Says("Megan", Urgent.Text);
        Says("Luke", Calls.OnMyWay);
        Assert.Equal([(true, null), (false, null)], Open().Select(c => (c.Own, c.Words)));
    }

    [Fact]
    public void Your_own_call_is_open_until_you_say_that_you_are_ok()
    {
        Says(null, Urgent.Text);
        Says("Luke", Calls.OnMyWay);
        Assert.Equal((true, ("Luke", Calls.OnMyWay)), (Assert.Single(Open()).Own, Open()[0].Words));
        Says(null, Calls.Ok).Failure = GroupFailure.NotTaken;
        Assert.Single(Open()); // it never left
        Says(null, Calls.Mistake);
        Assert.Empty(Open());
        Says(null, Urgent.Text);
        Assert.Single(Open());
    }

    [Fact]
    public void Calls_from_before_this_version_are_open_only_while_they_are_unseen()
    {
        Says("Megan", Urgent.Text);
        Says(null, Urgent.Text);
        Says("Owen", Urgent.Text);
        (since, crew.Unread) = (DateTimeOffset.UnixEpoch.AddMinutes(1), 1);
        Assert.Equal(["Owen"], Open().Select(c => c.Name));
    }

    [Fact]
    public void Red_ones_come_first_and_the_oldest_of_them()
    {
        Says("Megan", Urgent.Text);
        Answer(Calls.OnMyWay);
        Says("Owen", Urgent.Text);
        Says("Hannah", Urgent.Text);
        Assert.Equal(["Owen", "Hannah", "Megan"], Open().Select(c => c.Name));
    }

    [Fact]
    public void A_private_chat_has_them_too_and_what_was_done_is_saved()
    {
        var folder = Directory.CreateTempSubdirectory("meshtrail-calls-");
        try
        {
            var ana = new Chat { Peer = "AA", Texts = [new() { Id = 1, Text = Urgent.Text }, new() { Id = 2, Text = "need assistance" }] };
            Assert.Single(Calls.Of(ana, "Ana", default)).Give(Calls.OnMyWay);
            ana.Texts.Add(new() { Id = 3, Mine = true, Text = Calls.OnMyWay, Here = true });
            var saved = new MeshTrail.Platform.SavedChats(Path.Combine(folder.FullName, "chats.dat"));
            saved.Save(new ChatBook { Chats = [ana] });
            var kept = saved.Load();
            var call = Assert.Single(Calls.Of(kept.Chats[0], "Ana", default));
            Assert.Equal(("Ana", true), (call.Name, call.Calm));
            call.Hide();
            saved.Save(kept);
            Assert.Empty(Calls.Of(saved.Load().Chats[0], "Ana", default));
            ana.EndedHere = true;
            Assert.Empty(Calls.Of(ana, "Ana", default));
        }
        finally { folder.Delete(recursive: true); }
    }
}
