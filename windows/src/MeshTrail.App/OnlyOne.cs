namespace MeshTrail.App;

/// <summary>
/// One running app per person: a board talks to one app at a time. A second start asks the first to come forward. When the
/// first is already closing, the second waits until it is gone and then runs. Disposed on the thread that made it.
/// </summary>
public sealed class OnlyOne : IDisposable
{
    private readonly EventWaitHandle again;
    private readonly Mutex running;
    private RegisteredWaitHandle? listening;

    private OnlyOne(EventWaitHandle again, Mutex running) => (this.again, this.running) = (again, running);

    /// <summary>Null when another one runs and comes forward, or does not finish closing in time.</summary>
    public static OnlyOne? Start(string name, TimeSpan wait)
    {
        var again = new EventWaitHandle(false, EventResetMode.AutoReset, $@"Local\{name}", out var first);
        if (!first)
        {
            again.Set();
            again.Dispose();
            return null;
        }
        var running = new Mutex(false, $@"Local\{name}.Running");
        bool mine;
        try { mine = running.WaitOne(wait); }
        catch (AbandonedMutexException) { mine = true; } // the last one was stopped from outside
        if (mine) return new OnlyOne(again, running);
        running.Dispose();
        again.Dispose();
        return null;
    }

    /// <param name="called">Runs on another thread when the app is started again.</param>
    public void Listen(Action called) =>
        listening = ThreadPool.RegisterWaitForSingleObject(again, (_, _) => called(), null, Timeout.Infinite, executeOnlyOnce: false);

    /// <summary>From here on a new start waits for this one to end.</summary>
    public void Closing()
    {
        listening?.Unregister(null);
        again.Dispose();
    }

    public void Dispose()
    {
        Closing();
        running.ReleaseMutex();
        running.Dispose();
    }
}
