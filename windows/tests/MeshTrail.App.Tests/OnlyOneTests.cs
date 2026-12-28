using Xunit;

namespace MeshTrail.App.Tests;

public sealed class OnlyOneTests
{
    private static readonly TimeSpan Soon = TimeSpan.FromSeconds(10);
    private readonly string name = $"MeshTrail.Test.{Guid.NewGuid():N}";

    /// <summary>Another start of the app, on a thread of its own because the lock belongs to a thread.</summary>
    private sealed class Again
    {
        private readonly Thread thread;
        private bool ran;

        public Again(string name, TimeSpan wait)
        {
            thread = new Thread(() =>
            {
                using var second = OnlyOne.Start(name, wait);
                ran = second is not null;
            });
            thread.Start();
        }

        public bool EndsIn(TimeSpan time) => thread.Join(time);

        public bool Ran()
        {
            Assert.True(EndsIn(Soon));
            return ran;
        }
    }

    [Fact]
    public void A_second_start_calls_the_first_and_waits_only_for_one_that_closes()
    {
        using var called = new ManualResetEventSlim();
        Again next;
        using (var first = OnlyOne.Start(name, TimeSpan.Zero)!)
        {
            first.Listen(called.Set);
            Assert.False(new Again(name, Soon).Ran());
            Assert.True(called.Wait(Soon));
            first.Closing();
            Assert.False(new Again(name, TimeSpan.FromMilliseconds(50)).Ran()); // the first never ends: no second app next to it
            next = new Again(name, Soon);
            Assert.False(next.EndsIn(TimeSpan.FromMilliseconds(200)));
        }
        Assert.True(next.Ran());
    }
}
