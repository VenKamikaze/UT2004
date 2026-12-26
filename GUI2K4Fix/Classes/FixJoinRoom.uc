// Joins a private game by its room code, see doco/01-vnet-rooms.md
class FixJoinRoom extends UT2K4Browser_OpenIP;

// The relay's own, it leaves out what is easily mixed up
const ROOM_LETTERS = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
const ROOM_CODE_LEN = 6;

var automated FixDirectBox ch_Direct;
var automated GUILabel l_Error;
var() localized string BadCode;

// The code in what the player typed or pasted: a code, the name that OPEN takes, or a link to the web version
static function string FindCode(string Text)
{
	local int i;

	Text = Caps(Text);
	i = InStr(Text, "#ROOM=");
	if (i != -1)
		Text = Mid(Text, i + 6);
	ReplaceText(Text, " ", "");
	ReplaceText(Text, "-", "");
	if (Right(Text, 5) == ".ROOM")
		Text = Left(Text, Len(Text) - 5);
	if (Len(Text) != ROOM_CODE_LEN)
		return "";
	for (i = 0; i < ROOM_CODE_LEN; i++)
		if (InStr(ROOM_LETTERS, Mid(Text, i, 1)) == -1)
			return "";
	return Text;
}

function Execute()
{
	local string Code;

	Code = FindCode(ed_Data.GetText());
	if (Code == "")
		l_Error.Caption = BadCode;
	else
		ApplyURL(Locs(Code) $ ".room");
}

defaultproperties
{
	OKButtonHint="Join the game in this room."
	CancelButtonHint="Close this page without joining a room."
	EditBoxHint="The code that the host of a private game sees on the screen"
	BadCode="A room code has 6 letters and digits, without I, O, 0 and 1."

	Begin Object class=GUILabel Name=RoomDesc
		Caption="Join a Private Room"
		TextAlign=TXTA_Center
		StyleName="TextLabel"
		FontScale=FNS_Large
		WinWidth=1
		WinLeft=0
		WinTop=0.38
		WinHeight=32
	End Object
	l_Text=RoomDesc

	Begin Object class=moEditBox Name=RoomCodeBox
		Caption="Room Code: "
		LabelJustification=TXTA_Right
		CaptionWidth=0.55
		ComponentWidth=-1
		WinWidth=0.500000
		WinHeight=0.04
		WinLeft=0.160000
		WinTop=0.45
		TabOrder=0
	End Object
	ed_Data=RoomCodeBox

	Begin Object class=GUILabel Name=RoomError
		TextAlign=TXTA_Center
		StyleName="TextLabel"
		WinWidth=1
		WinLeft=0
		WinTop=0.495
		WinHeight=0.04
	End Object
	l_Error=RoomError

	Begin Object class=FixDirectBox Name=JoinDirectCheckBox
		CaptionWidth=0.9
		WinWidth=0.3
		WinHeight=0.04
		WinLeft=0.35
		WinTop=0.54
		TabOrder=3
	End Object
	ch_Direct=JoinDirectCheckBox
}
