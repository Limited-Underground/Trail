using Avalonia.Controls;
using Avalonia.Markup.Xaml;

namespace MeshTrail.App.Views;

public sealed partial class MainWindow : Window { public MainWindow() => AvaloniaXamlLoader.Load(this); }
public sealed partial class MessagesView : UserControl { public MessagesView() => AvaloniaXamlLoader.Load(this); }
public sealed partial class ContactsView : UserControl { public ContactsView() => AvaloniaXamlLoader.Load(this); }
public sealed partial class DeviceView : UserControl { public DeviceView() => AvaloniaXamlLoader.Load(this); }
public sealed partial class SetupView : UserControl { public SetupView() => AvaloniaXamlLoader.Load(this); }
