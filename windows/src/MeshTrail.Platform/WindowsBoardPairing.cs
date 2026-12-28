using MeshTrail.Core.Connection;
using Windows.Devices.Bluetooth;
using Windows.Devices.Enumeration;

namespace MeshTrail.Platform;

/// <summary>
/// Pairing with the six digits the board shows. Windows makes and keeps the keys; this app never sees them. The
/// digits go straight to Windows and are not kept or logged.
/// </summary>
public static class WindowsBoardPairing
{
    /// <param name="askDigits">Asks the person for the six digits; null when they cancel.</param>
    public static async Task PairAsync(BoardAddress address, Func<Task<string?>> askDigits, CancellationToken cancel)
    {
        using var device = await OpenAsync(address, cancel).ConfigureAwait(false)
            ?? throw Failed("Windows couldn't find your device. Restart it and try again.");
        var pairing = device.DeviceInformation.Pairing;
        if (pairing.IsPaired) return;
        if (!pairing.CanPair) throw Failed("Your device can't be paired now. Restart it and try again within a minute.");

        string? problem = null;
        async void OnRequested(DeviceInformationCustomPairing sender, DevicePairingRequestedEventArgs args)
        {
            var deferral = args.GetDeferral();
            try
            {
                if (args.PairingKind != DevicePairingKinds.ProvidePin)
                {
                    // The board always asks for the digits. Anything weaker is refused.
                    problem = "Your device offered pairing without a code. It was refused.";
                    return;
                }
                var digits = (await askDigits().ConfigureAwait(false))?.Trim();
                if (digits is null) problem = "Pairing was cancelled.";
                else if (digits.Length == 6 && digits.All(char.IsAsciiDigit)) args.Accept(digits);
                else problem = "The code is six digits.";
            }
            catch (Exception)
            {
                problem ??= "Pairing didn't finish. Restart your device and try again.";
            }
            finally
            {
                deferral.Complete();
            }
        }

        var custom = pairing.Custom;
        custom.PairingRequested += OnRequested;
        try
        {
            var result = await custom.PairAsync(DevicePairingKinds.ProvidePin | DevicePairingKinds.ConfirmOnly,
                DevicePairingProtectionLevel.EncryptionAndAuthentication).AsTask(cancel).ConfigureAwait(false);
            if (result.Status is DevicePairingResultStatus.Paired or DevicePairingResultStatus.AlreadyPaired) return;
            throw Failed(problem ?? result.Status switch
            {
                DevicePairingResultStatus.AuthenticationFailure => "The code didn't match. Restart your device and try again.",
                DevicePairingResultStatus.AuthenticationTimeout => "The code took too long. Restart your device and try again.",
                _ => $"Pairing didn't finish ({result.Status}). Restart your device and try again.",
            });
        }
        finally
        {
            custom.PairingRequested -= OnRequested;
        }
    }

    /// <summary>Makes Windows forget the pairing. The board still has this computer as its owner until it is reset.</summary>
    public static async Task ForgetAsync(BoardAddress address, CancellationToken cancel)
    {
        using var device = await OpenAsync(address, cancel).ConfigureAwait(false);
        if (device is null || !device.DeviceInformation.Pairing.IsPaired) return;
        var result = await device.DeviceInformation.Pairing.UnpairAsync().AsTask(cancel).ConfigureAwait(false);
        if (result.Status is not (DeviceUnpairingResultStatus.Unpaired or DeviceUnpairingResultStatus.AlreadyUnpaired))
            throw Failed("Windows couldn't forget the device. Remove it in Windows Settings, Bluetooth.");
    }

    private static Task<BluetoothLEDevice?> OpenAsync(BoardAddress address, CancellationToken cancel) =>
        BluetoothLEDevice.FromBluetoothAddressAsync(address.Value, WindowsBoardScanner.Kind(address)).AsTask(cancel)!;

    private static BoardException Failed(string text) => new(BoardProblem.Pairing, text);
}
