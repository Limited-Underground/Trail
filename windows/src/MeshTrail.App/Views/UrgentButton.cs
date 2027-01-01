using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Interactivity;
using Avalonia.Media;

namespace MeshTrail.App.Views;

public sealed class UrgentPressArgs(UrgentStep step) : RoutedEventArgs(UrgentButton.PressEvent)
{
    public UrgentStep Step => step;
}

/// <summary>The red button. It says when it is pressed and let go instead of being clicked; <see cref="Main"/> decides what counts.</summary>
public sealed class UrgentButton : Button
{
    public static readonly RoutedEvent<UrgentPressArgs> PressEvent = RoutedEvent.Register<UrgentButton, UrgentPressArgs>("Press", RoutingStrategies.Bubble);

    private IPointer? pointer;
    private Avalonia.Input.Key? key;
    private Window? window;

    protected override Type StyleKeyOverride => typeof(Button);

    private void Say(UrgentStep step) => RaiseEvent(new UrgentPressArgs(step));

    protected override void OnPointerPressed(PointerPressedEventArgs e)
    {
        if (!e.GetCurrentPoint(this).Properties.IsLeftButtonPressed || pointer is not null || key is not null) return;
        e.Handled = true;
        pointer = e.Pointer;
        pointer.Capture(this);
        Say(UrgentStep.Start);
    }

    protected override void OnPointerMoved(PointerEventArgs e)
    {
        if (e.Pointer == pointer && Outside(e)) Say(UrgentStep.Leave);
    }

    protected override void OnPointerReleased(PointerReleasedEventArgs e)
    {
        if (e.Pointer != pointer || e.InitialPressMouseButton != MouseButton.Left) return;
        e.Handled = true;
        pointer = null;
        if (Outside(e)) Say(UrgentStep.Leave);
        Say(UrgentStep.End);
    }

    private bool Outside(PointerEventArgs e) => !new Rect(Bounds.Size).Contains(e.GetPosition(this));

    protected override void OnPointerCaptureLost(PointerCaptureLostEventArgs e)
    {
        if (pointer is null) return;
        pointer = null;
        Say(UrgentStep.Leave);
    }

    protected override void OnKeyDown(KeyEventArgs e)
    {
        if (e.Key is not (Avalonia.Input.Key.Enter or Avalonia.Input.Key.Space))
        {
            base.OnKeyDown(e);
            return;
        }
        e.Handled = true;
        if (key is not null || pointer is not null) return;
        key = e.Key;
        Say(UrgentStep.Start);
    }

    protected override void OnKeyUp(KeyEventArgs e)
    {
        if (e.Key != key) return;
        e.Handled = true;
        key = null;
        Say(UrgentStep.End);
    }

    protected override void OnLostFocus(FocusChangedEventArgs e)
    {
        base.OnLostFocus(e);
        DropKey();
    }

    /// <summary>Another place gets to know when the key is let go.</summary>
    private void DropKey()
    {
        if (key is null) return;
        key = null;
        Say(UrgentStep.Leave);
    }

    protected override void OnClick() => Say(UrgentStep.Invoke);

    protected override void OnAttachedToVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnAttachedToVisualTree(e);
        window = TopLevel.GetTopLevel(this) as Window;
        if (window is not null) window.Deactivated += WindowLeft;
    }

    protected override void OnDetachedFromVisualTree(VisualTreeAttachmentEventArgs e)
    {
        base.OnDetachedFromVisualTree(e);
        if (window is not null) window.Deactivated -= WindowLeft;
        DropKey();
    }

    private void WindowLeft(object? sender, EventArgs e) => DropKey();
}

/// <summary>Shows only the left part of what is in it.</summary>
public sealed class LeftPart : Decorator
{
    public static readonly StyledProperty<double> PartProperty = AvaloniaProperty.Register<LeftPart, double>(nameof(Part), 1);

    public double Part
    {
        get => GetValue(PartProperty);
        set => SetValue(PartProperty, value);
    }

    protected override Size ArrangeOverride(Size finalSize)
    {
        var size = base.ArrangeOverride(finalSize);
        Cut(size);
        return size;
    }

    protected override void OnPropertyChanged(AvaloniaPropertyChangedEventArgs change)
    {
        base.OnPropertyChanged(change);
        if (change.Property == PartProperty) Cut(Bounds.Size);
    }

    private void Cut(Size size) => Clip = Part >= 1 ? null : new RectangleGeometry(new Rect(0, 0, size.Width * Part, size.Height));
}
