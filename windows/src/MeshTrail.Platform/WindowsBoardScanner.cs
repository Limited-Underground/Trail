using MeshTrail.Core.Connection;
using Windows.Devices.Bluetooth;
using Windows.Devices.Bluetooth.Advertisement;

namespace MeshTrail.Platform;

/// <summary>Looks for MeshTrail boards. Only looks: it connects to nothing.</summary>
public static class WindowsBoardScanner
{
    /// <summary>Calls back, on any thread, for each sighting of a board until cancelled.</summary>
    public static async Task ScanAsync(Action<FoundBoard> found, CancellationToken cancel)
    {
        var finder = new BoardFinder();
        var stopped = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        var watcher = new BluetoothLEAdvertisementWatcher { ScanningMode = BluetoothLEScanningMode.Active };
        watcher.Received += (_, args) =>
        {
            var address = new BoardAddress(args.BluetoothAddress, args.BluetoothAddressType == BluetoothAddressType.Random);
            if (finder.Add(address, args.Advertisement.ServiceUuids, args.Advertisement.LocalName, args.RawSignalStrengthInDBm) is { } board)
                found(board);
        };
        watcher.Stopped += (_, args) =>
        {
            if (args.Error == BluetoothError.Success) stopped.TrySetResult();
            else stopped.TrySetException(new BoardException(BoardProblem.Link, args.Error == BluetoothError.RadioNotAvailable
                ? "Bluetooth is off on this computer. Turn it on in Windows Settings."
                : "Windows couldn't look for devices. Is Bluetooth on?"));
        };
        try
        {
            watcher.Start();
        }
        catch (Exception e)
        {
            throw new BoardException(BoardProblem.Link, "This computer's Bluetooth can't be used. Is it on?", e);
        }
        try
        {
            await stopped.Task.WaitAsync(cancel).ConfigureAwait(false);
        }
        catch (OperationCanceledException)
        {
            // The caller has seen enough.
        }
        finally
        {
            if (watcher.Status is BluetoothLEAdvertisementWatcherStatus.Started) watcher.Stop();
        }
    }

    internal static async Task<bool> IsNearAsync(BoardAddress address, TimeSpan limit, CancellationToken cancel)
    {
        using var stop = CancellationTokenSource.CreateLinkedTokenSource(cancel);
        stop.CancelAfter(limit);
        var near = false;
        await ScanAsync(board =>
        {
            if (board.Address.Value != address.Value) return;
            near = true;
            try { stop.Cancel(); } catch (ObjectDisposedException) { }
        }, stop.Token).ConfigureAwait(false);
        cancel.ThrowIfCancellationRequested();
        return near;
    }

    internal static BluetoothAddressType Kind(BoardAddress address) =>
        address.Random ? BluetoothAddressType.Random : BluetoothAddressType.Public;
}
