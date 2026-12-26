// Whether browsers in a room connect to each other. Hidden where there are no direct connections, which is everywhere else.
class FixDirectBox extends moCheckBox;

function InitComponent(GUIController MyController, GUIComponent MyOwner)
{
	local string Direct;

	Super.InitComponent(MyController, MyOwner);
	Direct = PlayerOwner().ConsoleCommand("ROOM DIRECT");
	if (Direct == "")
		SetVisibility(False);
	else
		SetComponentValue(Direct == "1", True);
}

function DirectChanged(GUIComponent Sender)
{
	PlayerOwner().ConsoleCommand("ROOM DIRECT" @ int(IsChecked()));
}

defaultproperties
{
	Caption="Direct Connections"
	Hint="Browsers connect to each other where they can, which is faster. Players in the room can then learn each other's network addresses. Without it everything goes through the relay."
	OnChange=DirectChanged
}
