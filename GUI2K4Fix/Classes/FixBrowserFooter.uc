class FixBrowserFooter extends UT2K4Browser_Footer;

var automated moCheckBox ch_Web;
var automated GUIButton b_Room;

function InitComponent( GUIController MyController, GUIComponent MyOwner )
{
	// The buttons stand in this order, and Back stays the last one
	b_Back.TabOrder = b_Room.TabOrder + 1;
	Super.InitComponent(MyController, MyOwner);

	// The status text is right aligned, it gives up its left part to the Web check box
	t_StatusBar.WinLeft = 0.58;
	t_StatusBar.WinWidth = 0.42;

	// Only a build with rooms and a relay answers
	if ( PlayerOwner().ConsoleCommand("ROOM AVAILABLE") == "" )
	{
		RemoveComponent(b_Room);
		b_Room = None;
	}
}

function bool RoomClicked( GUIComponent Sender )
{
	return Controller.OpenMenu("GUI2K4Fix.FixJoinRoom");
}

defaultproperties
{
	Begin Object class=moCheckBox Name=OnlyWebCheckBox
		bStandardized=False
		WinWidth=0.3
		WinHeight=0.308203
		WinLeft=0.275
		WinTop=0.093073
		Caption="Web Capable Servers Only"
		Hint="Only display servers that browsers can join over WebRTC."
		CaptionWidth=0.9
		TabOrder=6
		bBoundToParent=True
		bScaleToParent=True
		FontScale=FNS_Small
	End Object
	ch_Web=OnlyWebCheckBox

	Begin Object Class=GUIButton Name=BrowserRoom
		Caption="JOIN ROOM"
		Hint="Join a private game by the code its host gave you."
		WinWidth=0.114648
		WinHeight=0.036482
		WinTop=0.085678
		WinLeft=0.65
		RenderWeight=2
		TabOrder=7
		bBoundToParent=True
		StyleName="FooterButton"
		OnClick=RoomClicked
	End Object
	b_Room=BrowserRoom
}
