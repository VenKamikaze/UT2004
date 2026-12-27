// Rooms: the game over a vnet relay, as a third transport beside the UDP socket and WebRTC. The host makes a room,
// whoever knows its six symbol code joins it, and neither needs an open port or the web master. doco/01-vnet-rooms.md
// has the design.
//
// A map change deletes the net driver, so the room belongs to a session that outlives it. A driver only has a port there.

// The standard headers go before the engine's, whose macros (check, clock, min, max) break them.
// The engine builds with /Zp4, vnet does not and takes structs of 64 bit members.
#define NOMINMAX
#pragma pack(push, 8)
#include <atomic>
#include <chrono>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <vector>
#if !__EMSCRIPTEN__
#include <thread>
#endif
#if UT_VNET
#include "vnet.h"
#endif
#pragma pack(pop)
#if __EMSCRIPTEN__
#include <emscripten.h>
#endif

#include "UnIpDrv.h"
#include "UnTcpNetDriver.h"
#include "WebRtc.h"
#include "Room.h"

IMPLEMENT_CLASS(URoomConnection);

#if UT_VNET

// With 4 byte packing on x64 vnet would read every pointer in its config from the wrong place
static_assert( alignof(vnet_config)>=alignof(void*), "vnet.h was included with the engine's struct packing" );

// How long a room is kept while no driver uses it. Loading a large map on a slow device takes a while.
#define ROOM_IDLE_TIME 120.0
// The relay closes a room that carried no data for 30 minutes, which one waiting for its first player would not
#define ROOM_KEEP_TIME 240.0
#define ROOM_RETRY_TIME 1.0
#define ROOM_MAX_RETRY_TIME 30.0
// The player's own connection gives up after ConnectionTimeout, so a client does not wait long between tries
#define ROOM_MAX_CLIENT_RETRY_TIME 4.0
// Datagrams vnet holds for a port, for a frame that takes long
#define ROOM_QUEUE 1024
// Contents that are only time-sensitive go out this often to a player. A listen server ticks as fast as it draws.
#define ROOM_MAX_FLUSH_RATE 60.f
// The relay gives a room up to 253 members
#define ROOM_MAX_MEMBER 253
#define ROOM_MAX_LOG 64

enum ERoomState { ROOM_Connecting, ROOM_Ready, ROOM_Lost, ROOM_Failed };

struct FRoomPacket
{
	INT Member, Port, Size;
	BYTE Data[ROOM_TAG+ROOM_MAX_PACKET];
};

// One place in one room. The game thread uses the vnet context directly, under Lock. A thread keeps the session alive
// while the game thread loads a map, as the relay drops a native member it has not heard for 15 seconds. That thread also
// makes the context, which looks the relay's name up. It calls nothing of the engine's.
struct FRoomSession
{
	// Set before the thread starts
	bool Host = false;
	bool Direct = true;
	std::string Relay, RelayWt, RelayUdp;

	// Guards the rest and every vnet call on Net
	std::mutex Lock;
	vnet* Net = nullptr;
	// The room a client joins, or the one a host has
	std::string Code;
	// The vnet ports of the drivers, with their sockets while there is a context
	std::map<INT,int> Ports;
	ERoomState State = ROOM_Connecting;
	int Error = 0;
	// Counts the times this session came into a room, which is each time a new address
	INT Entered = 0;
	INT Member = 0;
	// How the host's room is doing on the relay's page, VNET_LISTING_*, and which parts the relay leaves out
	int Listing = VNET_LISTING_NONE, ListingRefused = 0;
	bool Quit = false;
	int Refusals = 0;
	double IdleSince = 0, RetryTime = 0, RetryWait = ROOM_RETRY_TIME, KeepTime = 0;

	// vnet logs from inside its calls
	std::mutex LogLock;
	std::deque<std::string> Log;

	// The thread, or the browser's timers, are done with the session
	std::atomic<bool> Finished { false };
#if __EMSCRIPTEN__
	bool WakePending = false;
	int Timers = 0;
#else
	std::thread Thread;
#endif
};

// What a driver has of a room. Without a Session the server wanted a room but no relay is set.
struct FRoomPort
{
	FRoomSession* Session;
	INT Port;
	// What the driver has seen of the session
	INT Entered;
	ERoomState State;
	int Error;
	int Listing;
	double ListTime;
	std::vector<FRoomPacket> Inbox;
};

static double RoomSeconds()
{
	return std::chrono::duration<double>( std::chrono::steady_clock::now().time_since_epoch() ).count();
}

static vnet_addr RoomAddr( INT Member, INT Port )
{
	vnet_addr Addr = {};
	Addr.family = VNET_AF_IPV4;
	Addr.bytes[0] = 10;
	Addr.bytes[3] = (uint8_t)Member;
	Addr.port = (uint16_t)Port;
	return Addr;
}

static void RoomLog( void* User, int Level, const char* Text )
{
	FRoomSession& S = *(FRoomSession*)User;
	if( Level > VNET_LOG_INFO )
		return;
	std::lock_guard<std::mutex> Guard( S.LogLock );
	if( S.Log.size() < ROOM_MAX_LOG )
		S.Log.push_back( Text );
}

#if __EMSCRIPTEN__
static void RoomWake( void* User );
#endif

// Leaves the room. Called with the lock held.
static void CloseNet( FRoomSession& S )
{
	vnet_destroy( S.Net );
	S.Net = nullptr;
	S.Listing = VNET_LISTING_NONE;
	for( auto& Port : S.Ports )
		Port.second = -1;
}

// The context failed or could not be made. Called with the lock held.
static void SessionFailed( FRoomSession& S, int Error, double Now )
{
	CloseNet( S );
	S.Error = Error;
	// Trying again changes nothing about these. Another version of the protocol does not go away either, but a network change
	// in the middle of the handshake looks the same.
	bool Refused = Error==VNET_EPROTO && ++S.Refusals<3;
	bool Final = Error==VNET_EINVAL || Error==VNET_ENOTSUP || (Error==VNET_EPROTO && !Refused);
	// A player who was never in the room is told at once. One who was tries again, until the room is gone.
	if( !S.Host && !Refused )
		Final |= !S.Entered || Error==VNET_ENOROOM;
	S.State = Final ? ROOM_Failed : ROOM_Lost;
	// The relay gives a host's place in a room to nobody again, itself included. The next room has another code.
	if( S.Host )
		S.Code.clear();
	S.RetryTime = Now + S.RetryWait;
	S.RetryWait = std::min( S.RetryWait*2, S.Host ? ROOM_MAX_RETRY_TIME : ROOM_MAX_CLIENT_RETRY_TIME );
}

// Called with the lock held, after vnet_poll
static void CheckNet( FRoomSession& S, double Now )
{
	vnet_status_info Info;
	int State = vnet_status( S.Net, &Info );
	if( State==VNET_STATUS_FAILED )
		SessionFailed( S, Info.error, Now );
	else if( State==VNET_STATUS_READY )
	{
		if( S.State!=ROOM_Ready )
		{
			S.State = ROOM_Ready;
			S.Error = 0;
			S.Code = Info.room;
			S.Member = Info.self.bytes[3];
			S.Entered++;
			S.RetryWait = ROOM_RETRY_TIME;
			S.Refusals = 0;
			S.KeepTime = Now;
		}
		S.Listing = Info.listing;
		S.ListingRefused = Info.listing_refused;
		if( S.Host && Now-S.KeepTime > ROOM_KEEP_TIME && !S.Ports.empty() )
		{
			// Goes to the relay and back, and is dropped here as it is empty
			vnet_addr Self = RoomAddr( S.Member, S.Ports.begin()->first );
			vnet_sendto( S.Net, S.Ports.begin()->second, "", 0, &Self );
			S.KeepTime = Now;
		}
	}
}

// One step of a session, false once it is over. Runs on its thread, or on the web from the game loop and browser events,
// where the game may be suspended in a file read. So nothing here may call the engine.
static bool PumpSession( FRoomSession& S )
{
	double Now = RoomSeconds();
	std::string Code;
	{
		std::lock_guard<std::mutex> Guard( S.Lock );
		if( S.Ports.empty() && Now-S.IdleSince > ROOM_IDLE_TIME )
			S.Quit = true;
		if( S.Quit )
		{
			CloseNet( S );
			return false;
		}
		if( S.Net )
		{
			vnet_poll( S.Net );
			CheckNet( S, Now );
			return true;
		}
		if( S.State==ROOM_Failed || Now < S.RetryTime )
			return true;
		if( !S.Host )
			Code = S.Code;
	}

	// Outside the lock, as looking the relay's name up may take seconds
	vnet_config Config;
	vnet_config_init( &Config );
	Config.backend = VNET_BACKEND_RELAY_AUTO;
	Config.relay = S.Relay.c_str();
	Config.relay_wt = S.RelayWt.c_str();
	Config.relay_udp = S.RelayUdp.c_str();
	Config.room = Code.c_str();
	Config.rx_queue_len = ROOM_QUEUE;
	Config.log = RoomLog;
	Config.log_user = &S;
#if __EMSCRIPTEN__
	// A native build has no direct paths to try
	Config.direct = S.Direct ? VNET_DIRECT_AUTO : VNET_DIRECT_OFF;
	Config.wake = RoomWake;
	Config.wake_user = &S;
#endif
	int Error = VNET_EIO;
	vnet* Net = vnet_create( &Config, &Error );

	std::lock_guard<std::mutex> Guard( S.Lock );
	if( !Net )
		SessionFailed( S, Error, RoomSeconds() );
	else
	{
		S.Net = Net;
		for( auto& Port : S.Ports )
			Port.second = vnet_open( Net, (uint16_t)Port.first );
	}
	return true;
}

#if __EMSCRIPTEN__
// vnet's own timers only run inside vnet_poll and a hidden tab has no game loop, so the page polls once a second as well
static void RoomTimer( void* User )
{
	FRoomSession& S = *(FRoomSession*)User;
	if( !S.Finished && PumpSession( S ) )
		emscripten_async_call( RoomTimer, &S, 1000 );
	else
	{
		S.Finished = true;
		S.Timers--;
	}
}

static void RoomWakeCall( void* User )
{
	FRoomSession& S = *(FRoomSession*)User;
	S.WakePending = false;
	if( !S.Finished && !PumpSession( S ) )
		S.Finished = true;
	S.Timers--;
}

// vnet calls this from the browser event that brought a packet and takes no calls from it
static void RoomWake( void* User )
{
	FRoomSession& S = *(FRoomSession*)User;
	if( S.WakePending )
		return;
	S.WakePending = true;
	S.Timers++;
	emscripten_async_call( RoomWakeCall, &S, 0 );
}
#endif

static void StartSession( FRoomSession& S )
{
#if __EMSCRIPTEN__
	S.Timers++;
	emscripten_async_call( RoomTimer, &S, 0 );
#else
	S.Thread = std::thread( [&S]
	{
		while( PumpSession( S ) )
			std::this_thread::sleep_for( std::chrono::milliseconds(20) );
		S.Finished = true;
	});
#endif
}

// Game thread only. Never destroyed, a session's thread may still run while the statics go.
static std::vector<std::unique_ptr<FRoomSession>>& Sessions()
{
	static auto* List = new std::vector<std::unique_ptr<FRoomSession>>;
	return *List;
}

void RoomLeaveIdle()
{
	guard(RoomLeaveIdle);
	auto& List = Sessions();
	for( size_t i=List.size(); i-->0; )
	{
		FRoomSession& S = *List[i];
		{
			std::lock_guard<std::mutex> Guard( S.Lock );
			if( S.Ports.empty() && !S.Quit )
			{
				S.Quit = true;
				// At once, the thread may not get to it before the process ends
				CloseNet( S );
			}
		}
		if( !S.Finished )
			continue;
#if __EMSCRIPTEN__
		if( S.Timers )
			continue;
#else
		S.Thread.join();
#endif
		List.erase( List.begin()+i );
	}
	unguard;
}

// The relay a build was made for, for players who have none in their ini. The web version has none built in.
#ifndef UT_ROOM_RELAY_UDP
#define UT_ROOM_RELAY_UDP ""
#endif

// The relay setting this platform cannot do without
#if __EMSCRIPTEN__
#define ROOM_RELAY_KEY TEXT("RoomRelay")
#else
#define ROOM_RELAY_KEY TEXT("RoomRelayUdp")
#endif

#if __EMSCRIPTEN__
EM_JS_DEPS( RoomRelay, "$stringToUTF8" );

// The relay in the config.js of the page, empty for none
static const FString& PageRelay()
{
	static FString Relay;
	static bool Read = false;
	if( !Read )
	{
		char Text[512];
		EM_ASM( { stringToUTF8( Module.roomRelay || "", $0, $1 ); }, Text, (int)sizeof(Text) );
		Relay = ANSI_TO_TCHAR(Text);
		Read = true;
	}
	return Relay;
}
#endif

static FString RoomSetting( const TCHAR* Key )
{
#if __EMSCRIPTEN__
	// Only the site's, whatever the ini in the browser says. vnet derives the address for WebTransport from it.
	return appStricmp( Key, ROOM_RELAY_KEY ) ? FString() : PageRelay();
#else
	FString Value;
	GConfig->GetString( TEXT("IpDrv.TcpNetDriver"), Key, Value );
	if( !Value.Len() && !appStricmp( Key, ROOM_RELAY_KEY ) )
		Value = ANSI_TO_TCHAR(UT_ROOM_RELAY_UDP);
	return Value;
#endif
}

static UBOOL RoomDirect()
{
	UBOOL Direct = 1;
	GConfig->GetBool( TEXT("IpDrv.TcpNetDriver"), TEXT("RoomDirect"), Direct );
	return Direct;
}

// Whether the relay may show the host's rooms on its page, where anyone who sees them can join. So only when the host says so.
static UBOOL RoomListed()
{
	UBOOL Listed = 0;
	GConfig->GetBool( TEXT("IpDrv.TcpNetDriver"), TEXT("RoomListed"), Listed );
	return Listed;
}

// Tells the relay what its page says about the host's room. vnet only sends what has changed. Called with the lock held.
static void ListRoom( FRoomSession& S, ULevel* Level )
{
	ALevelInfo* Info = Level ? Level->GetLevelInfo() : NULL;
	if( !RoomListed() || !Info || !Info->Game )
	{
		vnet_set_listing( S.Net, NULL );
		return;
	}
	FString Text = FString( Level->GetOuter()->GetName() ) + TEXT(", ") + Info->Game->GameName;
	TArray<ANSICHAR> Utf8 = appToUtf8( *Text.Left( VNET_MAX_ROOM_INFO ) );
	char Link[VNET_MAX_JOIN_URL+1] = "";
#if __EMSCRIPTEN__
	EM_ASM( { stringToUTF8( Module.roomLink || "", $0, $1 ); }, Link, (int)sizeof(Link) );
#endif
	vnet_listing Listing = {};
	Listing.listed = 1;
	Listing.game = "UT2004";
	Listing.info = Utf8.GetTypedData();
	Listing.max_players = Clamp( Info->Game->MaxPlayers, 0, 255 );
	Listing.host_not_playing = Info->NetMode==NM_DedicatedServer;
	Listing.join_url = Link;
	if( vnet_set_listing( S.Net, &Listing )==VNET_EINVAL )
	{
		// A name of a mod or an address of the page that vnet does not take
		Listing.info = Listing.join_url = NULL;
		vnet_set_listing( S.Net, &Listing );
	}
}

// The session of a room, a new one unless a driver before this one left it, with a port opened on it. A Port of 0 picks
// one that no driver has. Null with Error set when no relay is set.
static FRoomPort* OpenRoom( bool Host, const FString& Code, INT Port, FString& Error )
{
	std::string Relay = TCHAR_TO_ANSI(*RoomSetting( TEXT("RoomRelay") )), RelayWt = TCHAR_TO_ANSI(*RoomSetting( TEXT("RoomRelayWt") )), RelayUdp = TCHAR_TO_ANSI(*RoomSetting( TEXT("RoomRelayUdp") ));
	if( !RoomSetting( ROOM_RELAY_KEY ).Len() )
	{
#if __EMSCRIPTEN__
		Error = TEXT("This site has no relay for rooms");
#else
		Error = FString::Printf( TEXT("No relay is set for rooms, that is %s in [IpDrv.TcpNetDriver]"), ROOM_RELAY_KEY );
#endif
		return NULL;
	}
	UBOOL Direct = RoomDirect();

	if( !Port )
	{
		// A client's next driver opens its port while the last one still has its own
		std::random_device Random;
		Port = 49152 + Random() % 16384;
	}
	FRoomSession* Found = NULL;
	for( auto& Session : Sessions() )
	{
		FRoomSession& S = *Session;
		std::lock_guard<std::mutex> Guard( S.Lock );
		if( S.Quit || S.State==ROOM_Failed || S.Host!=Host || S.Relay!=Relay || S.RelayWt!=RelayWt || S.RelayUdp!=RelayUdp
		||	(!Host && S.Code!=TCHAR_TO_ANSI(*Code)) || S.Ports.count( Port ) )
			continue;
		S.Ports[Port] = S.Net ? vnet_open( S.Net, (uint16_t)Port ) : -1;
#if __EMSCRIPTEN__
		if( S.Net && S.Direct!=(Direct!=0) )
			vnet_set_direct( S.Net, Direct ? VNET_DIRECT_AUTO : VNET_DIRECT_OFF );
#endif
		S.Direct = Direct!=0;
		Found = &S;
		break;
	}
	RoomLeaveIdle();
	if( !Found )
	{
		Sessions().push_back( std::make_unique<FRoomSession>() );
		Found = Sessions().back().get();
		Found->Host = Host;
		Found->Direct = Direct!=0;
		Found->Relay = Relay;
		Found->RelayWt = RelayWt;
		Found->RelayUdp = RelayUdp;
		if( !Host )
			Found->Code = TCHAR_TO_ANSI(*Code);
		Found->Ports[Port] = -1;
		StartSession( *Found );
	}
	FRoomPort* Room = new FRoomPort();
	Room->Session = Found;
	Room->Port = Port;
	return Room;
}

/*-----------------------------------------------------------------------------
	URoomConnection.
-----------------------------------------------------------------------------*/

// The engine limits and throttles by IPv4 address, and a member's 10.0.0.<Member> could be a player on the LAN as well.
// So a member goes by an address in 0.0.0.0/8, where nobody is, made from the room and the member. BanList.uc knows the
// range, a ban by address there would meet whoever gets the member's place next.
static sockaddr_in RoomPlayerAddr( const std::string& Code, INT Member, INT Port )
{
	sockaddr_in Addr;
	appMemzero( &Addr, sizeof(Addr) );
	Addr.sin_family = AF_INET;
	Addr.sin_port = htons( Port );
	Addr.sin_addr.s_addr = htonl( (appMemCrc( Code.data(), (INT)Code.size() ) & 0xFFFF)<<8 | Member );
	return Addr;
}

URoomConnection::URoomConnection( UNetDriver* InDriver, INT InMember, INT InPort, INT InEntered, const sockaddr_in& InAddr, EConnectionState InState, const FURL& InURL )
:	UTcpipConnection( INVALID_SOCKET, InDriver, InAddr, InState, 0, InURL )
,	Member( InMember )
,	MemberPort( InPort )
,	Entered( InEntered )
{
	appMemzero( Tag, sizeof(Tag) );
	MaxPacket = ROOM_MAX_PACKET;
	PacketOverhead = ROOM_PACKET_OVERHEAD;
	// The relay drops what a member sends past its limits, and the server's own rates are far above them
	MaxRate = 60000;
	GConfig->GetInt( TEXT("IpDrv.TcpNetDriver"), TEXT("RoomClientRate"), MaxRate );
	MaxRate = Max( MaxRate, 0 );
	// A client's frame rate is capped already, holding its input back would only add delay
	if( InState==USOCK_Open )
		MaxFlushRate = ROOM_MAX_FLUSH_RATE;
}

static void RoomSend( FRoomPort* Room, INT Member, INT Port, const void* Data, INT Count )
{
	if( !Room || !Room->Session )
		return;
	FRoomSession& S = *Room->Session;
	std::lock_guard<std::mutex> Guard( S.Lock );
	// Dropped while there is no room and in one the driver does not know of yet, the engine resends what needs to arrive
	if( !S.Net || S.State!=ROOM_Ready || S.Entered!=Room->Entered )
		return;
	vnet_addr To = RoomAddr( Member, Port );
	vnet_sendto( S.Net, S.Ports[Room->Port], Data, Count, &To );
}

void URoomConnection::LowLevelSend( void* Data, INT Count )
{
	guard(URoomConnection::LowLevelSend);
	clockScope(Driver->SendCycles);
	FRoomPort* Room = ((UTcpNetDriver*)Driver)->Room;
	if( Driver->ServerConnection==this )
	{
		BYTE Tagged[ROOM_TAG+ROOM_MAX_PACKET];
		if( Count > ROOM_MAX_PACKET )
			return;
		appMemcpy( Tagged, Tag, ROOM_TAG );
		appMemcpy( Tagged+ROOM_TAG, Data, Count );
		RoomSend( Room, Member, MemberPort, Tagged, ROOM_TAG+Count );
	}
	else
		RoomSend( Room, Member, MemberPort, Data, Count );
	unguard;
}

/*-----------------------------------------------------------------------------
	UTcpNetDriver.
-----------------------------------------------------------------------------*/

static FString RoomErrorText( int Error )
{
	switch( Error )
	{
		case VNET_ENOROOM:		return TEXT("There is no room with this code");
		case VNET_EROOMFULL:	return TEXT("The room is full");
		case VNET_ELIMIT:		return TEXT("The relay takes no more rooms or players at the moment");
		case VNET_EPROTO:		return TEXT("The relay speaks another version of the protocol");
		case VNET_ETIMEDOUT:
		case VNET_ECONNREFUSED:	return TEXT("The relay does not answer");
		case VNET_ECLOSED:		return TEXT("The relay ended the session");
	}
	return FString( vnet_strerror( Error ) );
}

// Never fails, the engine cannot go on without a listening driver. A server without a relay is still reached over UDP.
void UTcpNetDriver::RoomListen()
{
	guard(UTcpNetDriver::RoomListen);
	// Nothing tends to it in a room, and the game before may still be listed through it
	WebRtcHostClose();
	FString Error;
	Room = OpenRoom( true, FString(), ROOM_HOST_PORT, Error );
	if( !Room )
	{
		// Players asked for a private game, so it is not listed either
		Room = new FRoomPort();
		GWarn->Logf( TEXT("Room: %s"), *Error );
	}
	unguard;
}

UBOOL UTcpNetDriver::RoomConnect( FURL& ConnectURL, FString& Error )
{
	guard(UTcpNetDriver::RoomConnect);
	FString Code = HostTextRoomCode( *ConnectURL.Host );
	if( !Code.Len() )
	{
		Error = FString::Printf( TEXT("%s names no room, a code has %i letters and digits"), *ConnectURL.Host, HOST_ROOM_CODE_LEN );
		return 0;
	}
	Room = OpenRoom( false, Code, 0, Error );
	if( !Room )
		return 0;
	// The host made the room, so it is the first member
	URoomConnection* Connection = new URoomConnection( this, 1, ROOM_HOST_PORT, 0, RoomPlayerAddr( TCHAR_TO_ANSI(*Code), 1, ROOM_HOST_PORT ), USOCK_Pending, ConnectURL );
	std::random_device Random;
	for( INT i=0; i<ROOM_TAG; i++ )
		Connection->Tag[i] = (BYTE)Random();
	Connection->PacketOverhead += ROOM_TAG;
	ServerConnection = Connection;
	debugf( NAME_DevNet, TEXT("Game client in room %s"), *Code );
	ServerConnection->CreateChannel( CHTYPE_Control, 1, 0 );
	return 1;
	unguard;
}

static URoomConnection* FindPlayer( UTcpNetDriver* Driver, const BYTE* Tag )
{
	for( INT i=0; i<Driver->ClientConnections.Num(); i++ )
	{
		URoomConnection* Connection = (URoomConnection*)Driver->ClientConnections(i);
		if( Connection->GetClass()==URoomConnection::StaticClass() && !appMemcmp( Connection->Tag, Tag, ROOM_TAG ) )
			return Connection;
	}
	return NULL;
}

// A packet with a tag the server has no connection for. Accepts like the UDP path, a level that changes ignores it and
// a later one tries again.
static URoomConnection* AcceptMember( UTcpNetDriver* Driver, const std::string& Code, INT Entered, INT Member, INT Port, const BYTE* Tag )
{
	sockaddr_in Addr = RoomPlayerAddr( Code, Member, Port );
	if( WebRtcIpLimited( Driver, Addr, 0 ) || Driver->Notify->NotifyAcceptingConnection()!=ACCEPTC_Accept )
		return NULL;
	// One member sending many tags replaces its own connections
	INT Unchallenged = 0;
	URoomConnection* Oldest = NULL;
	for( INT i=0; i<Driver->ClientConnections.Num(); i++ )
	{
		URoomConnection* Other = (URoomConnection*)Driver->ClientConnections(i);
		if( Other->GetClass()!=URoomConnection::StaticClass() || Other->Member!=Member || Other->PassedChallenge )
			continue;
		Unchallenged++;
		if( !Oldest || Other->OpenedTime<Oldest->OpenedTime )
			Oldest = Other;
	}
	if( Unchallenged >= 2*(Driver->MaxConnPerIPPerMinute ? Driver->MaxConnPerIPPerMinute : 5) )
		delete Oldest;
	URoomConnection* Connection = new URoomConnection( Driver, Member, Port, Entered, Addr, USOCK_Open, FURL() );
	Connection->URL.Host = IpString( Addr.sin_addr );
	appMemcpy( Connection->Tag, Tag, ROOM_TAG );
	Driver->Notify->NotifyAcceptedConnection( Connection );
	Driver->ClientConnections.AddItem( Connection );
	debugf( TEXT("Room connection from %s, member %i"), *Connection->LowLevelGetRemoteAddress(), Member );
	return Connection;
}

void UTcpNetDriver::RoomTick()
{
	guard(UTcpNetDriver::RoomTick);
	if( !Room || !Room->Session )
		return;
	FRoomSession& S = *Room->Session;
#if __EMSCRIPTEN__
	if( !S.Finished )
		PumpSession( S );
#endif
	// Moved out, as a packet can end the level and with it Room
	std::vector<FRoomPacket> Inbox;
	Inbox.swap( Room->Inbox );
	Inbox.clear();
	std::string Code;
	ERoomState State;
	INT Error, Entered, Member, Listing, Refused;
	{
		std::lock_guard<std::mutex> Guard( S.Lock );
		if( S.Net )
		{
			vnet_poll( S.Net );
			CheckNet( S, RoomSeconds() );
		}
		if( S.Net && S.Host && RoomSeconds()-Room->ListTime > 1.0 )
		{
			ListRoom( S, Notify->NotifyGetLevel() );
			Room->ListTime = RoomSeconds();
		}
		if( S.Net )
		{
			clockScope(RecvCycles);
			int Socket = S.Ports[Room->Port];
			for( INT i=0; i<ROOM_QUEUE; i++ )
			{
				Inbox.emplace_back();
				FRoomPacket& Packet = Inbox.back();
				vnet_addr From;
				Packet.Size = vnet_recvfrom( S.Net, Socket, Packet.Data, sizeof(Packet.Data), &From );
				Packet.Member = From.bytes[3];
				Packet.Port = From.port;
				// Empty ones only keep the room open
				if( Packet.Size<=0 || !Packet.Port || Packet.Member==S.Member || Packet.Member<1 || Packet.Member>ROOM_MAX_MEMBER )
				{
					INT Result = Packet.Size;
					Inbox.pop_back();
					// Larger ones are no packets of the game's and are gone, anything else says there are none
					if( Result<0 && Result!=VNET_EMSGSIZE )
						break;
				}
			}
		}
		Code = S.Code;
		State = S.State;
		Error = S.Error;
		Entered = S.Entered;
		Member = S.Member;
		Listing = S.Listing;
		Refused = S.ListingRefused;
	}
	{
		std::deque<std::string> Log;
		{
			std::lock_guard<std::mutex> Guard( S.LogLock );
			Log.swap( S.Log );
		}
		for( auto& Line : Log )
			debugf( NAME_DevNet, TEXT("Room: %s"), *FString(Line.c_str()) );
	}

	URoomConnection* Server = (URoomConnection*)ServerConnection;
	// A client's driver can open on a session that is still coming back
	if( State==ROOM_Ready && Entered!=Room->Entered )
	{
		if( Server )
			debugf( TEXT("Room %s: joined as member %i"), *FString(Code.c_str()), Member );
		else
			debugf( TEXT("Room %s: players join with open %s.room"), *FString(Code.c_str()), *FString(Code.c_str()).Locs() );
		// The players of a room that is gone cannot come back, and the members of the next one get their addresses
		for( INT i=0; i<ClientConnections.Num(); i++ )
		{
			URoomConnection* Connection = (URoomConnection*)ClientConnections(i);
			if( Connection->GetClass()==URoomConnection::StaticClass() && Connection->Entered!=Entered )
				Connection->State = USOCK_Closed;
		}
		Room->Entered = Entered;
	}
	if( State!=Room->State || Error!=Room->Error )
	{
		if( State==ROOM_Lost || State==ROOM_Failed )
			GWarn->Logf( TEXT("Room: %s%s"), *RoomErrorText( Error ), State==ROOM_Lost ? TEXT(", trying again") : TEXT("") );
		if( State==ROOM_Failed && Server )
		{
			// The relay's answer, so the player gets the lost connection page and no automatic rejoin
			ConnectError = RoomErrorText( Error );
			Server->LastReceiveTime = Time;
			Server->State = USOCK_Closed;
		}
		Room->State = State;
		Room->Error = Error;
	}

	if( Listing!=Room->Listing && Listing!=VNET_LISTING_PENDING )
	{
		if( Listing==VNET_LISTING_LISTED )
			debugf( TEXT("Room %s: on the relay's page%s%s"), *FString(Code.c_str()), Refused & VNET_LISTING_NO_INFO ? TEXT(", without its text") : TEXT(""),
				Refused & VNET_LISTING_NO_LINK ? TEXT(", without a link, as the relay allows none to this site") : TEXT("") );
		else if( Listing==VNET_LISTING_UNSUPPORTED )
			debugf( TEXT("Room %s: the relay does not confirm that it shows the room, it may be old or have its page off"), *FString(Code.c_str()) );
		Room->Listing = Listing;
	}

	for( size_t i=0; i<Inbox.size() && Room; i++ )
	{
		FRoomPacket& Packet = Inbox[i];
		const BYTE* Data = Packet.Data;
		URoomConnection* Connection;
		if( ServerConnection )
		{
			// Any member can send to any other, only the server's packets count
			Connection = (URoomConnection*)ServerConnection;
			if( Packet.Member!=Connection->Member || Packet.Port!=Connection->MemberPort || Packet.Size>ROOM_MAX_PACKET )
				continue;
		}
		else
		{
			if( Packet.Size<=ROOM_TAG )
				continue;
			Connection = FindPlayer( this, Data );
			if( !Connection )
				Connection = AcceptMember( this, Code, Entered, Packet.Member, Packet.Port, Data );
			else if( Packet.Member!=Connection->Member || Packet.Port!=Connection->MemberPort )
			{
				// Lost its place and joined the room again
				debugf( TEXT("Player %s is now member %i of the room"), *Connection->LowLevelGetRemoteAddress(), Packet.Member );
				Connection->Member = Packet.Member;
				Connection->MemberPort = Packet.Port;
				Connection->RemoteAddr = RoomPlayerAddr( Code, Packet.Member, Packet.Port );
			}
			Data += ROOM_TAG;
			Packet.Size -= ROOM_TAG;
		}
		if( Connection && Connection->State!=USOCK_Closed )
			Connection->ReceivedRawPacket( const_cast<BYTE*>(Data), Packet.Size );
	}
	if( !Room )
		return;
	Room->Inbox.swap( Inbox );
	unguard;
}

// The driver's connections are gone and have sent their last packets
void UTcpNetDriver::RoomDestroy()
{
	guard(UTcpNetDriver::RoomDestroy);
	FRoomPort* Closing = Room;
	Room = NULL;
	if( !Closing )
		return;
	if( FRoomSession* S = Closing->Session )
	{
		std::lock_guard<std::mutex> Guard( S->Lock );
		auto Port = S->Ports.find( Closing->Port );
		if( S->Net )
			vnet_close( S->Net, Port->second );
		S->Ports.erase( Port );
		S->IdleSince = RoomSeconds();
	}
	delete Closing;
	if( GIsRequestingExit || !GIsRunning )
		RoomLeaveIdle();
	unguard;
}

void UTcpNetDriver::LeaveRoom()
{
	RoomDestroy();
	RoomLeaveIdle();
}

FString UTcpNetDriver::RoomCode()
{
	if( !Room || !Room->Session )
		return FString();
	std::lock_guard<std::mutex> Guard( Room->Session->Lock );
	return Room->Session->State==ROOM_Ready ? FString( Room->Session->Code.c_str() ) : FString();
}

FString UTcpNetDriver::RoomStatus()
{
	if( !Room )
		return FString();
	if( !Room->Session )
		return TEXT("Room: no relay is set, so nobody can join");
	std::lock_guard<std::mutex> Guard( Room->Session->Lock );
	FRoomSession& S = *Room->Session;
	if( S.State==ROOM_Ready )
		return FString::Printf( TEXT("Room code: %s%s"), *FString(S.Code.c_str()), S.Listing==VNET_LISTING_LISTED ? TEXT(" (public)") : TEXT("") );
	if( !S.Error )
		return TEXT("Room: connecting to the relay");
	return FString::Printf( TEXT("Room: %s%s"), *RoomErrorText( S.Error ), S.State==ROOM_Lost ? TEXT(", trying again") : TEXT("") );
}

// Sets a setting of the player's if Cmd has a value for it
static void RoomSwitch( const TCHAR* Cmd, const TCHAR* Key )
{
	while( appIsSpace(*Cmd) )
		Cmd++;
	if( *Cmd )
	{
		GConfig->SetBool( TEXT("IpDrv.TcpNetDriver"), Key, appAtoi( Cmd )!=0 );
		GConfig->Flush( 0 );
	}
}

// ROOM says how the room is doing. The menus use the rest, also in the menu, where Driver is null:
// ROOM AVAILABLE and ROOM CODE answer with nothing for no, ROOM DIRECT [0|1] with nothing where there are no direct paths.
// ROOM LISTED [0|1] is about the relay's page.
static UBOOL RoomExec( UNetDriver* Driver, const TCHAR* Cmd, FOutputDevice& Ar )
{
	guard(RoomExec);
	if( ParseCommand( &Cmd, TEXT("ROOM") ) )
	{
		if( ParseCommand( &Cmd, TEXT("AVAILABLE") ) )
		{
			if( RoomSetting( ROOM_RELAY_KEY ).Len() )
				Ar.Log( TEXT("1") );
		}
		else if( ParseCommand( &Cmd, TEXT("CODE") ) )
		{
			FString Code = Driver ? Driver->RoomCode() : FString();
			if( Code.Len() )
				Ar.Log( *Code );
		}
		else if( ParseCommand( &Cmd, TEXT("DIRECT") ) )
		{
#if __EMSCRIPTEN__
			RoomSwitch( Cmd, TEXT("RoomDirect") );
			Ar.Log( RoomDirect() ? TEXT("1") : TEXT("0") );
#endif
		}
		else if( ParseCommand( &Cmd, TEXT("LISTED") ) )
		{
			RoomSwitch( Cmd, TEXT("RoomListed") );
			Ar.Log( RoomListed() ? TEXT("1") : TEXT("0") );
		}
		else
		{
			FString Status = Driver ? Driver->RoomStatus() : FString();
			Ar.Log( Status.Len() ? *Status : TEXT("Not in a room") );
		}
		return 1;
	}
	return 0;
	unguard;
}

UBOOL UTcpNetDriver::Exec( const TCHAR* Cmd, FOutputDevice& Ar )
{
	return RoomExec( this, Cmd, Ar ) || Super::Exec( Cmd, Ar );
}

void RoomInit()
{
	GRoomExec = RoomExec;
}

#else

URoomConnection::URoomConnection( UNetDriver* InDriver, INT InMember, INT InPort, INT InEntered, const sockaddr_in& InAddr, EConnectionState InState, const FURL& InURL )
:	UTcpipConnection( INVALID_SOCKET, InDriver, InAddr, InState, 0, InURL )
{}
void URoomConnection::LowLevelSend( void* Data, INT Count ) {}
void RoomLeaveIdle() {}
void RoomInit() {}
struct FRoomPort {};
// The player asked for a private game, so it is still not listed
void UTcpNetDriver::RoomListen()
{
	Room = new FRoomPort;
	GWarn->Logf( TEXT("Room: this build has no rooms") );
}
UBOOL UTcpNetDriver::RoomConnect( FURL& ConnectURL, FString& Error )
{
	Error = TEXT("This build has no rooms");
	return 0;
}
void UTcpNetDriver::RoomTick() {}
void UTcpNetDriver::RoomDestroy()
{
	delete Room;
	Room = NULL;
}
void UTcpNetDriver::LeaveRoom() {}
FString UTcpNetDriver::RoomCode() { return FString(); }
FString UTcpNetDriver::RoomStatus() { return Room ? TEXT("Room: this build has no rooms, so nobody can join") : TEXT(""); }
UBOOL UTcpNetDriver::Exec( const TCHAR* Cmd, FOutputDevice& Ar )
{
	return Super::Exec( Cmd, Ar );
}

#endif
