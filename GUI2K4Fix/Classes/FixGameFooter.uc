// Footer of the host page with the check boxes for a room, a private game that players join by a code
class FixGameFooter extends UT2K4GameFooter;

var automated moCheckBox ch_Room;
var automated FixDirectBox ch_Direct;

function InitComponent(GUIController InController, GUIComponent InOwner)
{
	Super.InitComponent(InController, InOwner);

	// Only a build with rooms and a relay answers
	if (PlayerOwner().ConsoleCommand("ROOM AVAILABLE") == "")
	{
		RemoveComponent(ch_Room);
		RemoveComponent(ch_Direct);
		ch_Room = None;
		ch_Direct = None;
		return;
	}
	ch_Room.SetComponentValue(class'FixGamePageMP'.default.bPrivateRoom, True);
}

function RoomChanged(GUIComponent Sender)
{
	class'FixGamePageMP'.default.bPrivateRoom = ch_Room.IsChecked();
	class'FixGamePageMP'.static.StaticSaveConfig();
}

defaultproperties
{
	Begin Object class=moCheckBox Name=PrivateRoomCheckBox
		bStandardized=False
		WinWidth=0.18
		WinHeight=0.5
		WinLeft=0.02
		WinTop=0.3
		Caption="Private Room"
		Hint="The game is not listed. Players join it by a code that is shown once the game has started, and nobody has to forward a port."
		CaptionWidth=0.85
		TabOrder=3
		bBoundToParent=True
		bScaleToParent=True
		FontScale=FNS_Small
		OnChange=RoomChanged
	End Object
	ch_Room=PrivateRoomCheckBox

	Begin Object class=FixDirectBox Name=DirectCheckBox
		bStandardized=False
		WinWidth=0.25
		WinHeight=0.5
		WinLeft=0.27
		WinTop=0.3
		CaptionWidth=0.88
		TabOrder=4
		bBoundToParent=True
		bScaleToParent=True
		FontScale=FNS_Small
	End Object
	ch_Direct=DirectCheckBox
}
