class FixGamePageMP extends UT2K4GamePageMP;

var() globalconfig bool bPrivateRoom;

function StartGame(string GameURL, bool bAlt)
{
	local moCheckBox Room;

	// The box is gone without a relay, and then the saved setting does not count
	Room = FixGameFooter(t_Footer).ch_Room;
	if (Room != None && Room.IsChecked())
		GameURL $= "?Room";
	Super.StartGame(GameURL, bAlt);
}

defaultproperties
{
	PanelClass(0)="GUI2K4Fix.FixGameType"

	Begin Object class=FixGameFooter Name=FixMPFooter
		WinWidth=1.000000
		WinLeft=0.000000
		WinTop=0.957943
		RenderWeight=0.3
		PrimaryCaption="LISTEN"
		PrimaryHint="Start A Listen Server With These Settings"
		SecondaryCaption="DEDICATED"
		SecondaryHint="Start a Dedicated Server With These Settings"
		FontScale=FNS_Small
		Justification=TXTA_Left
		TextIndent=5
		TabOrder=8
	End Object
	t_Footer=FixMPFooter
}
