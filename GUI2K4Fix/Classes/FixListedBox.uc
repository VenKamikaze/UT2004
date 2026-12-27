// Whether the relay may show the host's room on its public page
class FixListedBox extends moCheckBox;

function InitComponent(GUIController MyController, GUIComponent MyOwner)
{
	Super.InitComponent(MyController, MyOwner);
	SetComponentValue(PlayerOwner().ConsoleCommand("ROOM LISTED") == "1", True);
}

function ListedChanged(GUIComponent Sender)
{
	PlayerOwner().ConsoleCommand("ROOM LISTED" @ int(IsChecked()));
}

defaultproperties
{
	Caption="List on Relay"
	Hint="Shows the room, its code and its map on the relay's public page. Anyone who sees the page can join. Without it only players who have the code can."
	OnChange=ListedChanged
}
