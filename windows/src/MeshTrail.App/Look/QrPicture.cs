using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;
using Net.Codecrete.QrCodeGenerator;

namespace MeshTrail.App.Look;

/// <summary>A code for a phone's camera: always black on white, with its white edge.</summary>
public sealed class QrPicture : Control
{
    private const int Edge = 4;
    public static readonly StyledProperty<string> TextProperty = AvaloniaProperty.Register<QrPicture, string>(nameof(Text), "");

    private QrCode? code;

    static QrPicture()
    {
        AffectsRender<QrPicture>(TextProperty);
        TextProperty.Changed.AddClassHandler<QrPicture>((p, _) => p.code = p.Text.Length == 0 ? null : QrCode.EncodeText(p.Text, QrCode.Ecc.Medium));
    }

    public QrPicture() => RenderOptions.SetEdgeMode(this, EdgeMode.Aliased);

    public string Text { get => GetValue(TextProperty); set => SetValue(TextProperty, value); }

    public override void Render(DrawingContext context)
    {
        if (code is null) return;
        var side = Math.Min(Bounds.Width, Bounds.Height);
        context.FillRectangle(Brushes.White, new Rect(0, 0, side, side));
        var one = Math.Floor(side / (code.Size + 2 * Edge));
        var start = (side - one * code.Size) / 2;
        for (var y = 0; y < code.Size; y++)
            for (var x = 0; x < code.Size; x++)
            {
                var from = x;
                while (x < code.Size && code.GetModule(x, y)) x++;
                if (x > from) context.FillRectangle(Brushes.Black, new Rect(start + from * one, start + y * one, (x - from) * one, one));
            }
    }
}
