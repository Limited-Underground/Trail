using Avalonia.Controls;
using Avalonia.Markup.Xaml;

namespace MeshTrail.App.Views;

public sealed partial class ContactsView : UserControl { public ContactsView() => AvaloniaXamlLoader.Load(this); }
public sealed partial class DeviceView : UserControl { public DeviceView() => AvaloniaXamlLoader.Load(this); }
public sealed partial class SetupView : UserControl { public SetupView() => AvaloniaXamlLoader.Load(this); }

public sealed partial class MessagesView : UserControl
{
    private readonly ScrollViewer scroll;
    private string peer = "";
    private bool atEnd = true;

    public MessagesView()
    {
        AvaloniaXamlLoader.Load(this);
        scroll = this.FindControl<ScrollViewer>("Scroll")!;
        // New messages come into view, unless the person has scrolled up to read.
        scroll.ScrollChanged += (_, e) =>
        {
            if (e.ExtentDelta.Y == 0 && e.ViewportDelta.Y == 0) atEnd = scroll.Offset.Y >= scroll.Extent.Height - scroll.Viewport.Height - 2;
            else if (atEnd) scroll.ScrollToEnd();
        };
    }

    protected override void OnDataContextChanged(EventArgs e)
    {
        base.OnDataContextChanged(e);
        if (DataContext is not MessagesPage page || page.Peer == peer) return;
        peer = page.Peer;
        atEnd = true;
        scroll.ScrollToEnd();
    }

    public void ScrollPage(bool down)
    {
        if (down) scroll.PageDown();
        else scroll.PageUp();
    }
}
