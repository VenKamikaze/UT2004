// What Room.cpp shares with the rest of the module, see doco/01-vnet-rooms.md.

// Relay, UDP and IP headers per packet
#define ROOM_PACKET_OVERHEAD 53
#define ROOM_MAX_PACKET 512
#define ROOM_TAG 8
// Every host listens on this port of its room, whatever its UDP port is
#define ROOM_HOST_PORT 7777

struct FRoomPort;

// A player in the room, or the server a player joined there. Its RemoteAddr is made up, see RoomPlayerAddr.
class URoomConnection : public UTcpipConnection
{
	DECLARE_CLASS(URoomConnection,UTcpipConnection,CLASS_Config|CLASS_Transient,IpDrv)
	NO_DEFAULT_CONSTRUCTOR(URoomConnection)

	// The other end's place in the room, 10.0.0.<Member>
	INT Member, MemberPort;
	// The session's Entered when this connection was made
	INT Entered;
	// A secret the client makes up and puts before each of its packets. The relay gives the address of a member who dropped out
	// to the next one who joins, and the member another one, so the host knows its players by this alone.
	BYTE Tag[ROOM_TAG];

	URoomConnection( UNetDriver* InDriver, INT InMember, INT InPort, INT InEntered, const sockaddr_in& InAddr, EConnectionState InState, const FURL& InURL );

	void LowLevelSend( void* Data, INT Count );
};

// Leaves the rooms no driver uses, before the player hosts or joins something else
void RoomLeaveIdle();

// Has the menu's ROOM commands answered
void RoomInit();
