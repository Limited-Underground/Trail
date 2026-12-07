using OpenTrail.Simulator.Core;

namespace OpenTrail.Simulator.Windows;

/// <summary>
/// Production-local composition for two synthetic companions. The caller owns
/// this runtime and must dispose it after every presenter/window has stopped
/// servicing clients.
/// </summary>
public sealed class WindowsSimulatorRuntime : IAsyncDisposable
{
    private readonly LocalLoopbackSimulator _simulator;
    private bool _disposed;

    public WindowsSimulatorRuntime()
    {
        _simulator = LocalLoopbackSimulator.Create();
    }

    public DualClientBridge Bridge
    {
        get
        {
            ObjectDisposedException.ThrowIf(_disposed, this);
            return _simulator.Bridge;
        }
    }

    public async ValueTask DisposeAsync()
    {
        if (_disposed) return;
        _disposed = true;
        try { await _simulator.Bridge.DisposeAsync().ConfigureAwait(false); }
        catch { throw new IOException("The simulator runtime did not close cleanly."); }
    }
}
