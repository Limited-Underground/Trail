using System.Text.Json;
using OpenTrail.Simulator.Core;
using OpenTrail.Simulator.Windows;

var failures = 0;
var groups = 0;

void Expect(bool condition, string message)
{
    if (condition) return;
    Console.Error.WriteLine($"FAIL: {message}");
    failures++;
}

Dictionary<string, object?> Device(
    string ordinal,
    string family,
    string firmware,
    string role = "third_party_companion",
    int protocol = 10,
    bool succeeded = true) => new()
{
    ["candidate"] = ordinal,
    ["runtime_query_succeeded"] = succeeded,
    ["runtime_board_family"] = family,
    ["runtime_firmware"] = firmware,
    ["runtime_protocol_version"] = protocol,
    ["runtime_role"] = role,
    ["runtime_identity_authoritative_for_flash"] = false,
    ["flashing_allowed"] = false,
};

string Evidence(params Dictionary<string, object?>[] devices) =>
    JsonSerializer.Serialize(new Dictionary<string, object?>
    {
        ["schema"] = "ot_companion_runtime_evidence_v0",
        ["read_only"] = true,
        ["state_changes_made"] = false,
        ["privacy"] = new Dictionary<string, object?>
        {
            ["local_ports_included"] = false,
            ["serial_numbers_included"] = false,
            ["hardware_instance_ids_included"] = false,
            ["device_locations_included"] = false,
            ["raw_responses_included"] = false,
            ["pairing_data_included"] = false,
            ["device_identity_included"] = false,
        },
        ["candidate_count"] = devices.Length,
        ["devices"] = devices,
    });

groups++;
var admitted = WindowsCompanionDiscovery.ParseRedactedEvidence(Evidence(
    Device("usb_candidate_1", "heltec_v4_oled", "v1.16.0-07a3ca9"),
    Device("usb_candidate_2", "seeed_wio_tracker_l1", "v1.17.0-727fc05"),
    Device("usb_candidate_3", "seeed_sensecap_solar", "v1.16.0-07a3ca9",
        role: "third_party_repeater", protocol: 0)));
Expect(admitted.Count == 2 &&
    admitted.Select(item => item.PublicLabel).SequenceEqual(
        new[] { "Heltec V4 OLED", "Wio Tracker L1" }) &&
    admitted.All(item => !item.ConnectionReady &&
        item.Source == SimulatorConnectionSource.CompatibleUsbCompanion),
    "only exact companion runtime tuples must become connection-blocked choices");

groups++;
var unsupported = WindowsCompanionDiscovery.ParseRedactedEvidence(Evidence(
    Device("usb_candidate_1", "heltec_v4_oled", "v9.9.9-fffffff"),
    Device("usb_candidate_2", "seeed_wio_tracker_l1", "v1.17.0-727fc05",
        protocol: 2),
    Device("usb_candidate_3", "heltec_v4_oled", "v1.16.0-07a3ca9",
        role: "third_party_repeater")));
Expect(unsupported.Count == 0,
    "unsupported firmware, protocol, and role observations must be omitted");

groups++;
var failedQuery = Device(
    "usb_candidate_1", "private ignored family", "private ignored firmware",
    succeeded: false);
var failedReduced = WindowsCompanionDiscovery.ParseRedactedEvidence(Evidence(failedQuery));
Expect(failedReduced.Count == 0,
    "a failed runtime query must not create a selectable device");

groups++;
var privateDevice = Device(
    "usb_candidate_1", "heltec_v4_oled", "v1.16.0-07a3ca9");
privateDevice["local_port"] = "private transport";
try
{
    _ = WindowsCompanionDiscovery.ParseRedactedEvidence(Evidence(privateDevice));
    Expect(false, "a private transport field must reject the entire roster");
}
catch (InvalidDataException) { }

groups++;
var privateEvidence = JsonSerializer.Deserialize<Dictionary<string, JsonElement>>(
    Evidence(Device("usb_candidate_1", "heltec_v4_oled", "v1.16.0-07a3ca9")))!;
var privacy = JsonSerializer.Deserialize<Dictionary<string, object?>>(
    privateEvidence["privacy"].GetRawText())!;
privacy["serial_numbers_included"] = true;
var privateRoot = new Dictionary<string, object?>
{
    ["schema"] = privateEvidence["schema"],
    ["read_only"] = privateEvidence["read_only"],
    ["state_changes_made"] = privateEvidence["state_changes_made"],
    ["privacy"] = privacy,
    ["candidate_count"] = privateEvidence["candidate_count"],
    ["devices"] = privateEvidence["devices"],
};
try
{
    _ = WindowsCompanionDiscovery.ParseRedactedEvidence(
        JsonSerializer.Serialize(privateRoot));
    Expect(false, "privacy flags must fail closed when any private class is present");
}
catch (InvalidDataException) { }

groups++;
try
{
    _ = WindowsCompanionDiscovery.ParseRedactedEvidence(Evidence(
        Device("usb_candidate_1", "heltec_v4_oled", "v1.16.0-07a3ca9"),
        Device("usb_candidate_1", "seeed_wio_tracker_l1", "v1.17.0-727fc05")));
    Expect(false, "duplicate public ordinals must reject the roster");
}
catch (InvalidDataException) { }

groups++;
var fakeProvider = new FixedProvider(Evidence(
    Device("usb_candidate_1", "heltec_v4_oled", "v1.16.0-07a3ca9")));
var discovery = new WindowsCompanionDiscovery(fakeProvider);
var discovered = await discovery.DiscoverAsync(CancellationToken.None);
Expect(fakeProvider.Calls == 1 && discovered.Count == 1 &&
    discovered[0].ToString() == "Heltec V4 OLED" &&
    CompanionEndpoint.CreateSessionPrivate().ToString() == "[private companion endpoint]",
    "the provider boundary must publish no endpoint or transport identifier");

groups++;
var local = LocalLoopbackSimulator.CreateWithAdditionalDiscovery(discovery);
await using (local.Bridge)
{
    var choices = await local.Bridge.RefreshDeviceChoicesAsync();
    Expect(choices.Count == 3 && choices.Count(choice => choice.ConnectionReady) == 2 &&
        choices.Count(choice => !choice.ConnectionReady) == 1,
        "composed discovery must keep two local choices and one blocked USB choice separate");
    var usb = choices.Single(choice => !choice.ConnectionReady);
    await local.Bridge.SelectDeviceAsync(SimulatorClientId.A, usb);
    await local.Bridge.ConnectAsync(SimulatorClientId.A);
    Expect(local.Bridge.GetSnapshot(SimulatorClientId.A).ConnectionState ==
        SimulatorConnectionState.Faulted,
        "the composed local transport must never be asked to open a USB choice");
}

groups++;
await using (var runtime = new WindowsSimulatorRuntime())
{
    var choices = await runtime.Bridge.RefreshDeviceChoicesAsync();
    Expect(choices.Count == 2 && choices.All(choice => choice.ConnectionReady),
        "the Windows runtime must offer only the two local simulated companions");
}

Console.WriteLine($"OpenTrail simulator Windows bridge: {groups} groups, {failures} failures");
return failures == 0 ? 0 : 1;

sealed class FixedProvider(string json) : IRedactedRuntimeEvidenceProvider
{
    public int Calls { get; private set; }

    public ValueTask<string> CollectAsync(CancellationToken cancellationToken)
    {
        cancellationToken.ThrowIfCancellationRequested();
        Calls++;
        return ValueTask.FromResult(json);
    }
}
