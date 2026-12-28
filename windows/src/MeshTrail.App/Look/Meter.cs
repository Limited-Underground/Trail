using Avalonia;
using Avalonia.Controls;
using Avalonia.Media;

namespace MeshTrail.App.Look;

/// <summary>A row of bars, oldest at the left, or one bar filled to a share. Values are 0 to 1.</summary>
public sealed class Meter : Control
{
    public static readonly StyledProperty<IReadOnlyList<double>?> ValuesProperty = AvaloniaProperty.Register<Meter, IReadOnlyList<double>?>(nameof(Values));
    public static readonly StyledProperty<IBrush?> FillProperty = AvaloniaProperty.Register<Meter, IBrush?>(nameof(Fill));
    public static readonly StyledProperty<IBrush?> TrackProperty = AvaloniaProperty.Register<Meter, IBrush?>(nameof(Track));

    static Meter() => AffectsRender<Meter>(ValuesProperty, FillProperty, TrackProperty);

    public IReadOnlyList<double>? Values { get => GetValue(ValuesProperty); set => SetValue(ValuesProperty, value); }
    public IBrush? Fill { get => GetValue(FillProperty); set => SetValue(FillProperty, value); }
    public IBrush? Track { get => GetValue(TrackProperty); set => SetValue(TrackProperty, value); }

    public override void Render(DrawingContext context)
    {
        var (width, height) = (Bounds.Width, Bounds.Height);
        if (Values is not { Count: > 0 } values) return;
        if (values.Count == 1)
        {
            if (Track is not null)
            {
                // The empty part is a field of dots.
                var dots = new Pen(Track, 1, new DashStyle([1, 2], 0));
                for (var y = 0; y < height; y += 3)
                    context.DrawLine(dots, new Point(0, y + 0.5), new Point(width, y + 0.5));
            }
            if (Fill is not null) context.FillRectangle(Fill, new Rect(0, 0, width * Math.Clamp(values[0], 0, 1), height));
            return;
        }
        var step = width / values.Count;
        for (var i = 0; i < values.Count; i++)
        {
            var bar = Math.Max(2, height * Math.Clamp(values[i], 0, 1));
            if (Fill is not null) context.FillRectangle(Fill, new Rect(i * step, height - bar, step + 0.5, bar));
        }
    }
}
