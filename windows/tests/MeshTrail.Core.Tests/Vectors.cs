namespace MeshTrail.Core.Tests;

/// <summary>The shared files in tests/fixtures, which the firmware, the Android app and the PC test tool check too.</summary>
internal static class Vectors
{
    public static byte[] Hex(string text) => text is "" or "-" ? [] : Convert.FromHexString(text);

    public static Dictionary<string, byte[]> Named(string file) =>
        Lines(file).Skip(1).Select(line => line.Split(',')).ToDictionary(c => c[0], c => Hex(c[1]));

    public static IEnumerable<string[]> Csv(string file) => Lines(file).Skip(1).Select(line => line.Split(','));

    public static IEnumerable<string[]> Tsv(string file) =>
        Lines(file).Where(line => !line.StartsWith('#')).Select(line => line.Split('\t'));

    private static IEnumerable<string> Lines(string file) =>
        File.ReadLines(Path.Combine(AppContext.BaseDirectory, "fixtures", file)).Where(line => line.Length > 0);
}
