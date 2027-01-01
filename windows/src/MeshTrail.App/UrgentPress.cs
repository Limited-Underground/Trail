namespace MeshTrail.App;

/// <summary>What the person does with the red button. <see cref="Invoke"/> comes from a screen reader, which can't hold it.</summary>
public enum UrgentStep { Start, End, Leave, Invoke }

/// <summary>
/// "Need assistance" goes only when it is meant: the button is held, or pressed and then pressed again. The caller gives the
/// time and looks in with <see cref="Passed"/>.
/// </summary>
/// <param name="hold">So long it is held.</param>
/// <param name="pause">After the first press a second one doesn't count yet, so a double click sends nothing.</param>
/// <param name="armed">So long the second press is waited for.</param>
public sealed class UrgentPress(TimeSpan hold, TimeSpan pause, TimeSpan armed)
{
    private TimeSpan? downAt;
    private TimeSpan? armedAt;
    private bool holds;

    public bool Holding => downAt is not null && holds;
    public bool Armed => armedAt is not null;

    /// <summary>How much of the hold is done, from 0 to 1.</summary>
    public double Part(TimeSpan now) => Holding ? Math.Clamp((now - downAt!.Value) / hold, 0, 1) : 0;

    public void Start(TimeSpan now, bool byHolding)
    {
        if (downAt is not null) return; // a key that is kept down comes again and again
        (downAt, holds) = (now, byHolding);
        if (byHolding) armedAt = null;
    }

    /// <summary>True when this was the second press. A hold has sent before, or it was too short.</summary>
    public bool End(TimeSpan now)
    {
        if (downAt is not { } from) return false;
        downAt = null;
        return !holds && Press(from, now);
    }

    public bool Invoke(TimeSpan now) => Press(now, now);

    private bool Press(TimeSpan from, TimeSpan now)
    {
        if (armedAt is not { } first || now - first >= armed)
        {
            armedAt = now;
            return false;
        }
        if (from - first < pause) return false;
        armedAt = null;
        return true;
    }

    /// <summary>The pointer or the keyboard went elsewhere: this press doesn't count.</summary>
    public void Leave() => downAt = null;

    public void Reset() => downAt = armedAt = null;

    /// <summary>True when the button was held long enough. Also ends the wait for a second press.</summary>
    public bool Passed(TimeSpan now)
    {
        if (armedAt is { } first && now - first >= armed) armedAt = null;
        if (!Holding || now - downAt < hold) return false;
        downAt = null;
        return true;
    }
}
