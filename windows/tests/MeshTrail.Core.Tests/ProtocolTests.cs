using System.Buffers.Binary;
using System.Text;
using MeshTrail.Core.Protocol;
using Xunit;

namespace MeshTrail.Core.Tests;

public class ProtocolTests
{
    [Fact]
    public void Frames_match_the_shared_vectors()
    {
        var rows = Vectors.Named("companion_protocol_v0_vectors.csv");
        var frame = Fragment.Decode(rows["action_request_11223344_a1b2c3d4"])!;
        Assert.Equal((FrameKind.ActionRequest, 0x11223344u, 0xa1b2c3d4u), (frame.Kind, frame.SessionNonce, frame.ExchangeId));
        Assert.Equal(Vectors.Hex("102030"), frame.Payload);
        Assert.Equal(rows["action_request_11223344_a1b2c3d4"], frame.Encode());
    }

    [Fact]
    public void Frames_that_are_not_whole_are_refused()
    {
        var good = new Fragment(FrameKind.NameRequest, 7, 9, [1, 2, 3], minor: 5).Encode()!;
        Assert.NotNull(Fragment.Decode(good));
        for (var length = 0; length < good.Length; length++) Assert.Null(Fragment.Decode(good.AsSpan(0, length)));
        Assert.Null(Fragment.Decode([.. good, 0]));
        foreach (var at in new[] { 0, 4, 7, 16, 17, 18 })
        {
            var bad = (byte[])good.Clone();
            bad[at] ^= 0x40;
            Assert.Null(Fragment.Decode(bad));
        }
        Assert.Null(new Fragment(FrameKind.NameRequest, 0, 9, [], minor: 5).Encode());
        Assert.Null(new Fragment(FrameKind.NameRequest, 7, 0, [], minor: 5).Encode());
        Assert.Null(new Fragment(FrameKind.NameRequest, 7, 9, new byte[129], minor: 5).Encode());
        Assert.Null(new Fragment(FrameKind.NameRequest, 7, 9, []).Encode()); // not a kind of profile 0
    }

    [Fact]
    public void Claim_matches_the_shared_vectors()
    {
        var rows = Vectors.Named("companion_authorization_wire_v0_vectors.csv");
        Assert.Equal(rows["claim_start_authorize"], Claim.EncodeStart());
        Assert.Equal(rows["claim_start_replace"], Claim.EncodeStart(Claim.Replace));
        Assert.Equal(Claim.Authorize, Claim.DecodeStatus(rows["claim_pending_authorize"])!.Purpose);
        var accepted = Claim.DecodeResult(rows["claim_accepted"])!;
        Assert.Equal((ClaimOutcome.Accepted, ClaimReason.None), (accepted.Outcome, accepted.Reason));
        var denied = Claim.DecodeResult(rows["claim_denied_unsupported"])!;
        Assert.Equal((ClaimOutcome.Denied, ClaimReason.Unsupported), (denied.Outcome, denied.Reason));
        Assert.Equal(ClaimOutcome.Replaced, Claim.DecodeResult(rows["claim_replaced"])!.Outcome);
        foreach (var name in rows.Keys.Where(k => k.StartsWith("otc0_claim_start") || k.StartsWith("otc0_claim_pending") || k.StartsWith("otc0_claim_accepted")))
            Assert.Equal(rows[name], Fragment.Decode(rows[name])!.Encode());
        Assert.DoesNotContain("A0A1", accepted.ToString(), StringComparison.OrdinalIgnoreCase);
    }

    [Fact]
    public void Authorization_info_is_read_in_both_forms()
    {
        var row = Vectors.Named("companion_gatt_authorization_v0_vectors.csv")["otb0_authorization_capability_session_11223344"];
        var old = AuthorizationInfo.Decode(row)!;
        Assert.Equal(0x11223344u, old.SessionNonce);
        Assert.Null(old.DeviceStep);
        byte[] current = [.. row, .. new byte[12]];
        current[4] = 1;
        current[20] = 3;
        current[22] = 1;
        var info = AuthorizationInfo.Decode(current)!;
        Assert.Equal(((ushort?)3, (ushort?)1), (info.DeviceStep, info.OldestAppStep));
        Assert.Null(AuthorizationInfo.Decode(current.AsSpan(0, 31)));
        Assert.DoesNotContain("287454020", info.ToString()); // the nonce
    }

    [Fact]
    public void Status_matches_the_shared_vectors()
    {
        var rows = Vectors.Named("companion_semantics_v0_vectors.csv");
        Assert.Equal(rows["snapshot_request"], StatusSnapshot.EncodeRequest());
        var s = StatusSnapshot.Decode(rows["status_snapshot"])!;
        Assert.Equal((RadioState.Ready, GnssState.Searching, PowerState.Low, SharingState.WaitingForFix), (s.Radio, s.Gnss, s.Power, s.Sharing));
    }

    [Fact]
    public void Configuration_info_frames_and_regions_match_the_shared_vectors()
    {
        int infos = 0, frames = 0, regions = 0, times = 0;
        foreach (var row in Vectors.Tsv("companion_configuration_v03.tsv"))
        {
            var (name, type, accepted, data, fields) = (row[0], row[1], row[2] == "1", Vectors.Hex(row[3]), row[4]);
            if (type == "info3")
            {
                infos++;
                var info = ConfigurationInfo.Decode(data, 3);
                Assert.True(info is not null == accepted, name);
                if (info is not null) Assert.Equal(data, info.Encode());
            }
            else if (type == "frame3" && accepted)
            {
                frames++;
                var f = Fragment.Decode(data)!;
                var expected = fields.Split('|');
                Assert.Equal((expected[0], expected[1], expected[2]), ($"{f.Kind}", $"{f.SessionNonce}", $"{f.ExchangeId}"));
                Assert.Equal(Vectors.Hex(expected[3]), f.Payload);
                Assert.Equal(data, f.Encode());
                if (!name.StartsWith("carry_time-frame")) continue;
                times++;
                Assert.Equal(f.Payload, DisplayTime.Decode(f.Payload)!.Encode());
            }
            else if (type == "region")
            {
                regions++;
                var region = RadioRegion.Decode(data);
                Assert.True(region is not null == accepted, name);
                if (region is null) continue;
                Assert.Equal(fields, $"{(byte)region.Kind}|{region.Status}|{region.Revision}|{region.Selection}");
                Assert.Equal(data, region.Encode());
            }
        }
        Assert.True(infos > 10 && frames > 100 && regions > 10 && times > 0, $"{infos} {frames} {regions} {times}");
        var five = new ConfigurationInfo(ConfigurationInfo.V1Profile, 0xff).Encode();
        Assert.Equal(5, ConfigurationInfo.Decode(five)!.Profile);
        Assert.Null(ConfigurationInfo.Decode(new ConfigurationInfo(5, 0xef).Encode()));
        Assert.Null(ConfigurationInfo.Decode(new ConfigurationInfo(3, 0xff).Encode()));
    }

    [Fact]
    public void Device_names_match_the_shared_vectors()
    {
        var count = 0;
        foreach (var row in Vectors.Tsv("companion_device_name_v1.tsv"))
        {
            count++;
            var data = Vectors.Hex(row[2]);
            var name = DeviceName.Decode(data);
            Assert.True(name is not null == (row[1] == "1"), row[0]);
            if (name is null) continue;
            Assert.Equal((row[3], row[4], row[5]), ($"{(byte)name.Kind}", $"{name.Reason}", $"{name.Revision}"));
            Assert.Equal(Vectors.Hex(row[6]), Encoding.UTF8.GetBytes(name.Name));
            Assert.Equal(data, name.Encode());
        }
        Assert.True(count > 100);
    }

    [Fact]
    public void Public_profiles_match_the_shared_vectors()
    {
        var count = 0;
        foreach (var row in Vectors.Csv("companion_public_profile_v1_vectors.csv"))
        {
            count++;
            var data = Vectors.Hex(row[7]);
            var profile = PublicProfile.Decode(data);
            Assert.True(profile is not null == (row[1] == "1"), row[0]);
            if (profile is null) continue;
            Assert.Equal((row[2], row[3], row[4], row[5]),
                ($"{(byte)profile.Kind}", $"{profile.Reason}", $"{profile.Revision}", profile.Visible ? "1" : "0"));
            Assert.Equal(Vectors.Hex(row[6]), Encoding.UTF8.GetBytes(profile.Name));
            Assert.Equal(data, profile.Encode());
        }
        Assert.True(count > 10);
    }

    [Fact]
    public void Device_ids_match_the_shared_vectors()
    {
        var rows = Vectors.Tsv("meshtrail_device_id_v1.tsv").ToList();
        Assert.NotEmpty(rows);
        foreach (var row in rows) Assert.Equal(row[1], DeviceId.Of(Vectors.Hex(row[0])));
        Assert.Null(DeviceId.Of(new byte[32]));
    }

    [Fact]
    public void Version_check_names_only_what_this_app_has()
    {
        var request = Compatibility.EncodeRequest();
        Assert.Equal("4F544356010000000100010080010000000000" + "00", Convert.ToHexString(request));
        byte[] answer = [.. "OTCV"u8, 1, 9, 9, 9, 0, 2, 0, 1, 0, 0xff, 0, 0, 0, 0, 0, 0, 0, 0x55];
        var c = Compatibility.Decode(answer)!; // bytes 5 to 7 and the last one are from a later board
        Assert.Equal((CompatibilityStatus.Ok, (ushort)2), (c.Status, c.DeviceStep));
        Assert.True(c.Has(Compatibility.Feature.PublicProfile));
        Assert.False(c.Has(Compatibility.Feature.RegionConfiguration)); // bit 8: not in this answer
        answer[4] = 2;
        Assert.Null(Compatibility.Decode(answer));
    }

    [Fact]
    public void Device_parameters_are_read_and_checked()
    {
        var record = FakeBoard.Parameters();
        var p = DeviceParameters.Decode(record)!;
        Assert.Equal(((ushort?)3900, (byte?)80, (PowerSource?)PowerSource.BatteryOnly, (GnssFix?)GnssFix.Fix, (byte?)7, "1.0.0-test"),
            (p.BatteryMillivolts, p.BatteryPercent, p.Source, p.Gnss, p.Satellites, p.FirmwareVersion));
        Assert.Equal(TimeSpan.FromSeconds(100), p.Uptime);
        Assert.Equal(8, DeviceParameters.EncodeFirstPageRequest().Length);
        Assert.Equal("4F5444510101000009000000", Convert.ToHexString(DeviceParameters.EncodeSecondPageRequest(9)));
        BinaryPrimitives.WriteUInt16LittleEndian(record.AsSpan(36), 5000);
        Assert.Null(DeviceParameters.Decode(record));
    }

    [Fact]
    public void Radio_memory_storage_and_restart_are_read_and_checked()
    {
        var p = DeviceParameters.Decode(FakeBoard.AllParameters())!;
        Assert.Equal(new LastPacket(-71, 38, 906_875_000, TimeSpan.FromSeconds(12)), p.Packet);
        Assert.Equal(new RadioCounters(1209, 1204, 3377, 12, 4, 2, 3, 3), p.Radio);
        Assert.Equal((87u, ResetReason.PowerOn, new FreeMemory(118_432, 96_208)), (p.ChannelWaits, p.LastRestart, p.Memory));
        Assert.Equal((5_120u, 2_944u, new StorageUse(312, 1008)), (p.MainStackFree, p.BluetoothStackFree, p.Storage));
        var none = DeviceParameters.Decode(FakeBoard.Parameters())!;
        Assert.Null(none.Packet ?? none.Radio ?? none.Memory ?? (object?)none.Storage);
        // One wrong value each: signal over 0, frequency, lowest memory over the free, stack, storage sum, reset reason, hidden data.
        foreach (var (at, value) in new[] { (53, 0x01), (59, 0x00), (130, 0xff), (139, 0x01), (152, 0x00), (116, 0x09), (117, 0x01) })
        {
            var b = FakeBoard.AllParameters();
            b[at] = (byte)value;
            Assert.True(DeviceParameters.Decode(b) is null, $"byte {at}");
        }
        // The board answers 5 seconds after it measured.
        var later = FakeBoard.AllParameters();
        BinaryPrimitives.WriteUInt32LittleEndian(later.AsSpan(12), 5000);
        Assert.Equal((TimeSpan.FromSeconds(17), TimeSpan.FromSeconds(187_205)), (DeviceParameters.Decode(later)!.Packet!.Age, DeviceParameters.Decode(later)!.Uptime));
    }

    [Fact]
    public void Bytes_from_anywhere_never_break_a_codec()
    {
        var random = new Random(725);
        var starts = new[] { "OTC0", "OTB0", "OTP0", "OTF0", "OTN0", "OTCV", "OTNC", "OTPC", "OTRC", "OTTC", "OTDP", "OTDR" };
        for (var i = 0; i < 60_000; i++)
        {
            var b = new byte[random.Next(0, 230)];
            random.NextBytes(b);
            if (b.Length >= 6)
            {
                Encoding.ASCII.GetBytes(starts[i % starts.Length]).CopyTo(b, 0);
                b[4] = (byte)random.Next(0, 2);
            }
            Fragment.Decode(b);
            AuthorizationInfo.Decode(b);
            ConfigurationInfo.Decode(b);
            Claim.DecodeStatus(b);
            Claim.DecodeResult(b);
            StatusSnapshot.Decode(b);
            Compatibility.Decode(b);
            DeviceName.Decode(b);
            PublicProfile.Decode(b);
            RadioRegion.Decode(b);
            DisplayTime.Decode(b);
            DeviceParameters.Page(b, 0);
            DeviceParameters.Decode(b);
        }
    }
}
