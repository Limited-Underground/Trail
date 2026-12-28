using MeshTrail.Core.Connection;
using MeshTrail.Platform;
using Xunit;

namespace MeshTrail.Core.Tests;

public class DeviceTests
{
    private static readonly BoardAddress One = new(1, false);

    [Fact]
    public void A_board_without_an_owner_is_found_with_its_setup_code()
    {
        var finder = new BoardFinder();
        Assert.Null(finder.Add(One, [], "K7M2QX", -60)); // the name first, the service in the next report
        Assert.Equal(new FoundBoard(One, true, "K7M2QX", -58), finder.Add(One, [BoardUuids.Pairable], null, -58));
        Assert.Null(finder.Add(new(2, false), [Guid.NewGuid()], "Speaker", -40));
        Assert.Null(finder.Add(new(3, false), [BoardUuids.Pairable, BoardUuids.Service], "K7M2QX", -40));
        Assert.Null(finder.Add(new(4, false), [BoardUuids.Pairable], "K7M20X", -40)!.Code); // 0 is not used in a code
    }

    [Fact]
    public void A_board_that_gets_an_owner_is_no_longer_pairable()
    {
        var finder = new BoardFinder();
        finder.Add(One, [BoardUuids.Pairable], "K7M2QX", -60);
        Assert.Equal(new FoundBoard(One, false, null, -61), finder.Add(One, [BoardUuids.Service], null, -61));
    }

    [Fact]
    public async Task The_message_size_is_waited_for()
    {
        var reads = 0;
        Task<int> Settle(Func<int> read, Func<bool> connected, int ms) =>
            MessageSize.SettledAsync(read, connected, 151, TimeSpan.FromMilliseconds(ms), TimeSpan.FromMilliseconds(1), default);
        Assert.Equal(247, await Settle(() => ++reads > 3 ? 247 : 23, () => true, 5000));
        Assert.Equal(23, await Settle(() => 23, () => true, 20));
        Assert.Equal(23, await Settle(() => 23, () => false, 5000));
    }

    [Fact]
    public void Saved_boards_are_encrypted_and_come_back()
    {
        var folder = Directory.CreateTempSubdirectory("meshtrail-");
        try
        {
            var path = Path.Combine(folder.FullName, "inside", "boards.dat");
            var boards = new SavedBoards(path);
            Assert.Empty(boards.Load());
            boards.Save(new SavedBoard(5, true, "Ridge radio"));
            boards.Save(new SavedBoard(6, false, "Cabin"));
            boards.Save(new SavedBoard(5, true, "Creek camp"));
            Assert.Equal(["Cabin", "Creek camp"], new SavedBoards(path).Load().Select(b => b.Name));
            Assert.DoesNotContain("Cabin", System.Text.Encoding.Latin1.GetString(File.ReadAllBytes(path)));
            boards.Forget(new BoardAddress(6, false));
            Assert.Equal("Creek camp", Assert.Single(boards.Load()).Name);
            File.WriteAllBytes(path, [1, 2, 3]);
            Assert.Throws<InvalidDataException>(() => boards.Load());
            boards.SetAside();
            Assert.Empty(boards.Load());
            Assert.True(File.Exists(path + ".unreadable"));
        }
        finally
        {
            folder.Delete(recursive: true);
        }
    }

    [Fact]
    public void An_address_never_shows_in_text()
    {
        Assert.DoesNotContain("12345", new BoardAddress(12345, false).ToString());
        Assert.DoesNotContain("12345", new SavedBoard(12345, false, "Cabin").ToString());
        Assert.DoesNotContain("12345", new FoundBoard(new BoardAddress(12345, false), true, null, -50).ToString());
    }

    [Fact]
    public void The_version_comes_from_versions_json_and_says_dev()
    {
        using var versions = System.Text.Json.JsonDocument.Parse(File.ReadAllBytes(Path.Combine(AppContext.BaseDirectory, "fixtures", "versions.json")));
        var number = versions.RootElement.GetProperty("windows_app").GetString();
        var built = typeof(BoardSession).Assembly.GetCustomAttributes(false)
            .OfType<System.Reflection.AssemblyInformationalVersionAttribute>().Single().InformationalVersion;
        Assert.Equal($"{number}-dev", built.Split('+')[0]);
    }
}
