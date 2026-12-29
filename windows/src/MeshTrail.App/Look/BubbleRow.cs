using Avalonia;
using Avalonia.Controls;

namespace MeshTrail.App.Look;

/// <summary>Puts a message on its side of the chat, at most three quarters wide: others left, yours right.</summary>
public sealed class BubbleRow : Decorator
{
    public static readonly StyledProperty<bool> MineProperty = AvaloniaProperty.Register<BubbleRow, bool>(nameof(Mine));

    static BubbleRow() => AffectsArrange<BubbleRow>(MineProperty);

    public bool Mine { get => GetValue(MineProperty); set => SetValue(MineProperty, value); }

    protected override Size MeasureOverride(Size available)
    {
        if (Child is null) return default;
        Child.Measure(available.WithWidth(available.Width * 0.75));
        return Child.DesiredSize;
    }

    protected override Size ArrangeOverride(Size size)
    {
        if (Child is null) return size;
        var width = Math.Min(Child.DesiredSize.Width, size.Width);
        Child.Arrange(new Rect(Mine ? size.Width - width : 0, 0, width, size.Height));
        return size;
    }
}
