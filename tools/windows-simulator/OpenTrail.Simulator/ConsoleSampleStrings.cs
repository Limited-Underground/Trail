namespace OpenTrail.Simulator;

public static class ConsoleSampleStrings
{
    // Keep simulator branding and sample-screen copy together for localization.
    public const string ProductName = "Limited Underground MeshTrail";
    public const string ConsoleName = ProductName + " Console";
    public const string SimulatorTitle = ConsoleName + " Simulator";
    public const string ClientTitleFormat = SimulatorTitle + " — Client {0}";
    public const string ClientLabelFormat = ConsoleName + " {0}";
    public const string ClientAutomationFormat = "{0} virtual touchscreen simulator";
    public const string LoopbackEvidence = ProductName + " · simulated messages, no authenticated device delivery";
    public const string StartupError =
        "The two native portable UI sessions could not be started safely. No device connection was opened.";
    public const string Title = "Conversations";
    public const string WindowTitle = SimulatorTitle + " — " + Title;
    public const string SampleData = "Simulator · Sample data";
    public const string Group = "Group";
    public const string GroupName = "Pine Ridge Crew";
    public const string CreatedGroupName = "Weekend Trail Crew";
    public const string CreateGroup = "Create sample group";
    public const string PreviewGroup = "Preview group invite";
    public const string OutsideGroup = "Outside the group";
    public const string DirectName = "Morgan";
    public const string GroupInvitation = "Sample group invitation";
    public const string GroupMember = "Joined sample group";
    public const string GroupAdmin = "You created this sample group";
    public const string LocationPolicy = "Group location policy";
    public const string PreviewLocationPolicy = "Preview admin policy";
    public const string LocationOff = "Off";
    public const string LocationPreferred = "Preferred";
    public const string LocationRequired = "Required";
    public const string OffDetails = "Members do not share location with this group.";
    public const string PreferredDetails = "Members are asked to share and can join without sharing.";
    public const string RequiredDetails = "Members must agree to share before they can join.";
    public const string JoinWithoutSharing = "Join without sharing";
    public const string JoinAndShare = "Join and share";
    public const string RequiredRefusal = "Joining is incomplete. This group requires location sharing.";
    public const string GroupSharingOn = "Your location sharing is on in this sample group.";
    public const string GroupSharingOff = "Your location sharing is off in this sample group.";
    public const string GroupSharingConsent = "Share my location with this group";
    public const string DirectInvitation = "Invite Morgan to a conversation";
    public const string DirectPending = "Invitation sent · waiting for sample acceptance";
    public const string DirectStarted = "Sample conversation started";
    public const string DirectInviteDetails = "Location sharing starts after the invitation is accepted.";
    public const string ShareOnAcceptance = "Share my location if accepted";
    public const string PeerShareOnAcceptance = "Morgan shares their location when accepting";
    public const string SendInvite = "Send sample invite";
    public const string AcceptInvite = "Accept as Morgan";
    public const string DirectShare = "Share my location";
    public const string DirectLocationSharing = "Conversation location sharing";
    public const string PeerDirectShare = "Morgan shares their location";
    public const string AddReply = "Add sample reply";
    public const string SampleSelf = "You";
    public const string SampleSender = "Casey";
    public const string SampleGroupSecondSender = "Avery";
    public const string SampleGroupFirst = "Meet at the north trailhead after breakfast?";
    public const string SampleGroupSecond = "Works for me. I’ll bring the paper map.";
    public const string SampleDirectFirst = "I found the turnoff by the wooden bridge.";
    public const string SampleReply = "Got it. Thanks for the update.";
    public const string NewGroupHint = "Your sample group is ready for a conversation.";

    // Delivery wording under a sent message. It says only what the Tracker reported.
    public const string DeliverySending = "Sending…";
    public const string DeliverySentGroupFormat = "Sent to {0} · {1} delivered";
    public const string DeliveryNotReachableFormat = " · {0} can't receive yet";
    public const string DeliveryAllFormat = "Delivered to all {0}";
    public const string DeliveryPartialFormat = "Delivered to {0} of {1}";
    public const string DeliveryNobodyReachable = "Not sent · nobody in the group can receive yet";
    public const string DeliverySentDirect = "Sent · waiting for delivery";
    public const string DeliveryDelivered = "Delivered";
    public const string DeliveryFailed = "Not delivered";
    public const string DeliveryUnknown = "Not confirmed · the Tracker didn't answer. Check before sending again.";
    public const string DeliveryRefusedFormat = "Not sent · {0}";
    public const string ReasonUnavailable = "the Tracker can't send right now";
    public const string ReasonRefused = "the Tracker refused it";
    public const string ReasonStaleGroup = "the group changed";
    public const string ReasonMissingGroup = "this group isn't on the Tracker";
    public const string ReasonBusy = "the Tracker is busy";
    public const string ReasonBlocked = "this person is blocked";
    public const string ReasonFull = "the Tracker has no room";
    public const string ReasonExpired = "the conversation expired";
    public const string ReasonStaleDirect = "the conversation changed";
    public const string ReceivedConflict = "This message number arrived before with different text.";
    public const string ReceivedMissingFormat = "{0} earlier from this person didn't arrive.";
}
