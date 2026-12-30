using System.Runtime.InteropServices.WindowsRuntime;
using MeshTrail.Core.Connection;
using MeshTrail.Core.Protocol;
using Windows.Devices.Bluetooth;
using Windows.Devices.Bluetooth.GenericAttributeProfile;

namespace MeshTrail.Platform;

/// <summary>One link to a paired board, over Windows' own Bluetooth interface.</summary>
public sealed class WindowsBoardLink(BoardAddress address, Action<byte[]> onFrame, Action onLost) : IBoardLink
{
    private const byte NotAuthenticated = 0x05;
    private const byte NotEncrypted = 0x0f;
    private static readonly TimeSpan FindLimit = TimeSpan.FromSeconds(15);
    private static readonly TimeSpan StepLimit = TimeSpan.FromSeconds(20);

    private BluetoothLEDevice? device;
    private GattSession? session;
    private GattDeviceService? service;
    private GattCharacteristic? info;
    private GattCharacteristic? command;
    private GattCharacteristic? stream;
    private readonly TaskCompletionSource active = new(TaskCreationOptions.RunContinuationsAsynchronously);
    private volatile bool dropped;
    private volatile bool closing;

    public async Task OpenAsync(CancellationToken cancel)
    {
        // A link opened by address alone was dropped by the board at a bench: find it first (I-462).
        if (!await WindowsBoardScanner.IsNearAsync(address, FindLimit, cancel).ConfigureAwait(false))
            throw Failed("Your device wasn't found. Is it on and close to this computer?");

        await StepAsync("find", async stop =>
        {
            device = await BluetoothLEDevice.FromBluetoothAddressAsync(address.Value, WindowsBoardScanner.Kind(address)).AsTask(stop).ConfigureAwait(false)
                ?? throw Failed("Windows couldn't open your device.");
            if (!device.DeviceInformation.Pairing.IsPaired) throw PairingLost();
        }, cancel).ConfigureAwait(false);

        await StepAsync("connect", async stop =>
        {
            session = await GattSession.FromDeviceIdAsync(device!.BluetoothDeviceId).AsTask(stop).ConfigureAwait(false);
            session.SessionStatusChanged += OnSessionStatus;
            session.MaintainConnection = true;
            if (session.SessionStatus == GattSessionStatus.Active) active.TrySetResult();
            await active.Task.WaitAsync(stop).ConfigureAwait(false);
        }, cancel).ConfigureAwait(false);

        await StepAsync("services", async stop =>
        {
            // Windows 11 build 26300 refused to look for this one service uncached (0x80070016), so all are read. Uncached,
            // because a firmware update can change them.
            var found = await device!.GetGattServicesAsync(BluetoothCacheMode.Uncached).AsTask(stop).ConfigureAwait(false);
            Check(found.Status, found.ProtocolError);
            foreach (var one in found.Services)
            {
                if (service is null && one.Uuid == BoardUuids.Service) service = one;
                else one.Dispose();
            }
            if (service is null) throw NoService();
            var parts = await service.GetCharacteristicsAsync(BluetoothCacheMode.Uncached).AsTask(stop).ConfigureAwait(false);
            Check(parts.Status, parts.ProtocolError);
            GattCharacteristic Part(Guid id) => parts.Characteristics.FirstOrDefault(c => c.Uuid == id) ?? throw NoService();
            info = Part(BoardUuids.ProtocolInfo);
            command = Part(BoardUuids.Command);
            stream = Part(BoardUuids.Stream);
        }, cancel).ConfigureAwait(false);

        var size = await MessageSize.SettledAsync(() => session!.MaxPduSize, () => !dropped, ConfigurationInfo.MinimumMtu,
            TimeSpan.FromSeconds(5), TimeSpan.FromMilliseconds(100), cancel).ConfigureAwait(false);
        if (size < ConfigurationInfo.MinimumMtu) throw Failed("The connection didn't settle. Try again.");

        await StepAsync("subscribe", async stop =>
        {
            stream!.ValueChanged += OnValue;
            var result = await stream.WriteClientCharacteristicConfigurationDescriptorWithResultAsync(
                GattClientCharacteristicConfigurationDescriptorValue.Indicate).AsTask(stop).ConfigureAwait(false);
            Check(result.Status, result.ProtocolError);
        }, cancel).ConfigureAwait(false);
    }

    public async Task<byte[]> ReadInfoAsync(CancellationToken cancel)
    {
        byte[] value = [];
        await StepAsync("read", async stop =>
        {
            var result = await info!.ReadValueAsync(BluetoothCacheMode.Uncached).AsTask(stop).ConfigureAwait(false);
            Check(result.Status, result.ProtocolError);
            value = result.Value.ToArray();
        }, cancel).ConfigureAwait(false);
        return value;
    }

    public Task WriteAsync(byte[] frame, CancellationToken cancel) => StepAsync("write", async stop =>
    {
        var result = await command!.WriteValueWithResultAsync(frame.AsBuffer(), GattWriteOption.WriteWithResponse).AsTask(stop).ConfigureAwait(false);
        if (result is { Status: GattCommunicationStatus.ProtocolError, ProtocolError: { } code } && !IsPairingError(code))
            throw new WriteRefusedException(code);
        Check(result.Status, result.ProtocolError);
    }, cancel);

    /// <summary>Runs one Bluetooth step with a time limit; whatever Windows throws becomes words for the person.</summary>
    private async Task StepAsync(string step, Func<CancellationToken, Task> run, CancellationToken cancel)
    {
        using var limit = CancellationTokenSource.CreateLinkedTokenSource(cancel);
        limit.CancelAfter(StepLimit);
        try
        {
            await run(limit.Token).ConfigureAwait(false);
        }
        catch (BoardException e)
        {
            e.Step ??= step;
            throw;
        }
        catch (Exception e) when (e is not WriteRefusedException && !cancel.IsCancellationRequested)
        {
            throw new BoardException(BoardProblem.Link, dropped ? $"Your device closed the connection ({step})."
                : e is OperationCanceledException ? $"Your device didn't answer in time ({step})."
                : $"The Bluetooth connection failed ({step}).", e) { Step = step, Cause = BoardException.CauseOf(e) };
        }
    }

    private static bool IsPairingError(byte code) => code is NotAuthenticated or NotEncrypted;

    private static void Check(GattCommunicationStatus status, byte? code)
    {
        if (status == GattCommunicationStatus.Success) return;
        if (status == GattCommunicationStatus.ProtocolError && code is { } c && IsPairingError(c)) throw PairingLost();
        var cause = $"{status}{(code is { } n ? $" 0x{n:x2}" : "")}";
        throw new BoardException(BoardProblem.Link, status == GattCommunicationStatus.Unreachable
            ? "Your device can't be reached. Is it on and close to this computer?"
            : $"The Bluetooth connection failed ({cause}).") { Cause = cause };
    }

    private static BoardException Failed(string text) => new(BoardProblem.Link, text);
    private static BoardException NoService() => Failed("This device doesn't have the MeshTrail service.");
    private static BoardException PairingLost() => new(BoardProblem.PairingLost,
        "This computer and your device are no longer paired. Forget the device here, then set it up again.");

    private void OnValue(GattCharacteristic sender, GattValueChangedEventArgs args)
    {
        if (!closing) onFrame(args.CharacteristicValue.ToArray());
    }

    private void OnSessionStatus(GattSession sender, GattSessionStatusChangedEventArgs args)
    {
        if (args.Status == GattSessionStatus.Active)
        {
            active.TrySetResult();
        }
        else if (active.Task.IsCompleted && !closing)
        {
            dropped = true;
            onLost();
        }
    }

    /// <summary>Windows closes the link only when every object made for it is released.</summary>
    public ValueTask DisposeAsync()
    {
        closing = true;
        if (stream is not null) stream.ValueChanged -= OnValue;
        if (session is not null)
        {
            session.SessionStatusChanged -= OnSessionStatus;
            session.MaintainConnection = false;
        }
        service?.Dispose();
        session?.Dispose();
        device?.Dispose();
        info = command = stream = null;
        service = null;
        session = null;
        device = null;
        return ValueTask.CompletedTask;
    }
}
