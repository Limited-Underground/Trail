using Avalonia.Controls;
using Avalonia.Markup.Xaml;

namespace MeshTrail.App.Views;

public sealed partial class ContactsView : UserControl { public ContactsView() => AvaloniaXamlLoader.Load(this); }
public sealed partial class DeviceView : UserControl { public DeviceView() => AvaloniaXamlLoader.Load(this); }
public sealed partial class SetupView : UserControl { public SetupView() => AvaloniaXamlLoader.Load(this); }

public sealed partial class BubblesContactsView : UserControl { public BubblesContactsView() => AvaloniaXamlLoader.Load(this); }
public sealed partial class BubblesDeviceView : UserControl { public BubblesDeviceView() => AvaloniaXamlLoader.Load(this); }

/// <summary>A call for assistance stays across the top of every other page, also over a dialog, until it is answered or hidden in its chat.</summary>
public sealed partial class AssistanceStrip : UserControl { public AssistanceStrip() => AvaloniaXamlLoader.Load(this); }

/// <summary>The open calls for assistance, on top of their chat in both looks.</summary>
public sealed partial class CallBars : UserControl { public CallBars() => AvaloniaXamlLoader.Load(this); }

/// <summary>The messages that go with one click, above the message box in both looks.</summary>
public sealed partial class QuickBar : UserControl { public QuickBar() => AvaloniaXamlLoader.Load(this); }

/// <summary>Everything around a page, once for each look. Both have a "PagePlace" and a "DialogPlace".</summary>
public sealed partial class TerminalShell : UserControl { public TerminalShell() => AvaloniaXamlLoader.Load(this); }
public sealed partial class BubblesShell : UserControl { public BubblesShell() => AvaloniaXamlLoader.Load(this); }

public sealed partial class MessagesView : ChatView
{
    public MessagesView()
    {
        AvaloniaXamlLoader.Load(this);
        Follow();
    }
}

public sealed partial class BubblesMessagesView : ChatView
{
    public BubblesMessagesView()
    {
        AvaloniaXamlLoader.Load(this);
        Follow();
    }
}

/// <summary>The Messages page in either look: a "Scroll" with the messages and a box "Write".</summary>
public abstract class ChatView : UserControl
{
    private ScrollViewer scroll = null!;
    private string peer = "";
    private bool atEnd = true;

    protected void Follow()
    {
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
