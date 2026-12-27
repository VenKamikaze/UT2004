// Rooms on a vnet relay (IpDrv/Src/Room.cpp). The relay is a small one in here that speaks the native protocol, and the
// players are members it makes up.
#pragma pack(push,8)
#include "UnSocketApi.h"
#include <atomic>
#include <chrono>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#pragma pack(pop)

#include "TestEngine.h"
#include "UnNet.h"

typedef std::vector<unsigned char> FBytes;

class FTestRelay
{
public:
	INT Port = 0;
	// Frames the host sent
	std::atomic<int> Creates { 0 }, Keepalives { 0 }, SelfData { 0 }, Leaves { 0 };
	// The relay forgets its rooms, as after a restart
	std::atomic<bool> Forget { false };
	// What the host wants on the relay's page: how often it asked, the last request's flags and players, its texts
	std::atomic<int> Listings { 0 }, ListFlags { 0 }, ListPlayers { 0 };

	FTestRelay()
	{
		Socket = socket( AF_INET, SOCK_DGRAM, 0 );
		sockaddr_in Address;
		memset( &Address, 0, sizeof(Address) );
		Address.sin_family = AF_INET;
		Address.sin_addr.s_addr = htonl( INADDR_LOOPBACK );
		bind( Socket, (sockaddr*)&Address, sizeof(Address) );
		SOCKLEN Size = sizeof(Address);
		getsockname( Socket, (sockaddr*)&Address, &Size );
		Port = ntohs( Address.sin_port );
		SetNonBlocking( Socket );
		Thread = std::thread( [this]{ Run(); } );
	}
	~FTestRelay()
	{
		Stop = true;
		Thread.join();
		closesocket( Socket );
	}
	std::string Code()
	{
		std::lock_guard<std::mutex> Guard( Lock );
		return RoomCode;
	}
	std::string ListText( unsigned char Type )
	{
		std::lock_guard<std::mutex> Guard( Lock );
		return Texts[Type];
	}
	// A packet of member 10.0.0.<Member>:<From> to the host's port, after the player's 8 characters
	void Send( INT Member, INT From, const char* Tag, const void* Data, INT Count )
	{
		std::lock_guard<std::mutex> Guard( Lock );
		FBytes Frame = { 0x10, 10, 0, 0, (unsigned char)Member, 7777>>8, 7777&0xFF, (unsigned char)(From>>8), (unsigned char)From };
		Frame.insert( Frame.end(), Tag, Tag+strlen(Tag) );
		Frame.insert( Frame.end(), (const unsigned char*)Data, (const unsigned char*)Data+Count );
		sendto( Socket, (const char*)Frame.data(), (int)Frame.size(), 0, (sockaddr*)&Host, sizeof(Host) );
	}
	// The packets the host sent to 10.0.0.<Member> since the last call
	std::vector<FBytes> Take( INT Member )
	{
		std::lock_guard<std::mutex> Guard( Lock );
		std::vector<FBytes> Result;
		Result.swap( Sent[Member] );
		return Result;
	}

private:
	decltype(socket(0,0,0)) Socket;
	std::thread Thread;
	std::atomic<bool> Stop { false };
	std::mutex Lock;
	std::string RoomCode;
	sockaddr_in Host = {};
	std::map<INT,std::vector<FBytes>> Sent;
	std::map<unsigned char,std::string> Texts;
	// The host's request, which it repeats until the answer arrives
	FBytes Nonce;
	unsigned char Token[16] = {};

	// Only standard library calls, the engine is the game thread's
	void Run()
	{
		while( !Stop )
		{
			unsigned char D[1500];
			sockaddr_in From;
			SOCKLEN Size = sizeof(From);
			INT Count = (INT)recvfrom( Socket, (char*)D, sizeof(D), 0, (sockaddr*)&From, &Size );
			if( Count<=0 )
			{
				std::this_thread::sleep_for( std::chrono::milliseconds(1) );
				continue;
			}
			std::lock_guard<std::mutex> Guard( Lock );
			if( Forget.exchange( false ) )
				memset( Token, 0xEE, sizeof(Token) );
			if( D[0]==0x01 && Count>=64 )
			{
				FBytes Asked( D+2, D+10 );
				if( Asked!=Nonce )
				{
					Nonce = Asked;
					Creates++;
					RoomCode = std::string("ABCDE") + (char)('A'+Creates);
					memset( Token, Creates, sizeof(Token) );
				}
				Host = From;
				FBytes Reply = { 0x81, D[1] };
				Reply.insert( Reply.end(), Nonce.begin(), Nonce.end() );
				Reply.insert( Reply.end(), { 10, 0, 0, 1 } );
				Reply.insert( Reply.end(), Token, Token+16 );
				Reply.insert( Reply.end(), RoomCode.begin(), RoomCode.end() );
				// 33 members, a keepalive each second
				Reply.insert( Reply.end(), { 33, 1 } );
				sendto( Socket, (const char*)Reply.data(), (int)Reply.size(), 0, (sockaddr*)&From, sizeof(From) );
			}
			else if( Count>=17 && memcmp( D+1, Token, 16 ) )
			{
				// ERROR(NO_SESSION) for a token of a room that is gone
				unsigned char Reply[11] = { 0x82, 1, 0, 0, 0, 0, 0, 0, 0, 0, 7 };
				sendto( Socket, (const char*)Reply, sizeof(Reply), 0, (sockaddr*)&From, sizeof(From) );
			}
			else if( D[0]==0x04 && Count>=17 )
			{
				Keepalives++;
				sendto( Socket, "\x04", 1, 0, (sockaddr*)&From, sizeof(From) );
			}
			else if( (D[0]==0x08 && Count>=22) || (D[0]==0x09 && Count>=21) )
			{
				// LISTING and ROOM_INFO, both answered with a LISTING_ACK
				INT Head = D[0]==0x08 ? 22 : 21;
				Texts[D[0]] = std::string( D+Head, D+Count );
				if( D[0]==0x08 )
				{
					Listings++;
					ListFlags = D[19];
					ListPlayers = D[20];
				}
				unsigned char Reply[5] = { 0x83, D[17], D[18], D[0], 0 };
				sendto( Socket, (const char*)Reply, sizeof(Reply), 0, (sockaddr*)&From, sizeof(From) );
			}
			else if( D[0]==0x03 )
				Leaves++;
			else if( D[0]==0x10 && Count>=25 )
			{
				if( D[20]==1 )
					SelfData++;
				else
					Sent[D[20]].push_back( FBytes( D+25, D+Count ) );
			}
		}
	}
};

static const TCHAR* RoomURL = TEXT("DM-Rankin?game=XGame.xDeathMatch?MinPlayers=4?QuickStart=true?Room");

static void Travel( const TCHAR* URL )
{
	GTestEngine->Exec( *FString::Printf( TEXT("servertravel %s"), URL ) );
	RunGame( 6.f );
	ASSERT_LT( GTestEngine->GLevel->GetLevelInfo()->TimeSeconds, 6.f ) << "no map change to " << TCHAR_TO_ANSI(URL);
}

// Server travel takes the options along, so a game out of the room starts from its own URL as a menu does
static void LeaveRoom()
{
	FString Error;
	GTestEngine->Browse( FURL( NULL, TEXT("DM-Rankin?game=XGame.xDeathMatch?MinPlayers=4?QuickStart=true"), TRAVEL_Absolute ), NULL, Error );
	RunGame( 0.5f );
}

// The relay answers in real time
template<class T> static bool WaitFor( T Done, INT Milliseconds=5000 )
{
	for( INT i=0; i<Milliseconds/20; i++ )
	{
		RunGame( 0.02f );
		if( Done() )
			return true;
		std::this_thread::sleep_for( std::chrono::milliseconds(20) );
	}
	return false;
}

static UNetConnection* FindRoomConnection()
{
	UNetDriver* Driver = GTestEngine->GLevel->NetDriver;
	for( INT i=0; i<Driver->ClientConnections.Num(); i++ )
		if( !appStricmp( Driver->ClientConnections(i)->GetClass()->GetName(), TEXT("RoomConnection") ) )
			return Driver->ClientConnections(i);
	return NULL;
}

// An unreliable bunch on channel 5, which a connection that is not open yet refuses
static void SendFirstPacket( FTestRelay& Relay, INT Member, INT Port, const char* Tag )
{
	FBitWriter Packet( 512*8 );
	Packet.WriteInt( 1, MAX_PACKETID );
	Packet.WriteBit( 0 );
	Packet.WriteBit( 0 );
	Packet.WriteBit( 0 );
	Packet.WriteInt( 5, UNetConnection::MAX_CHANNELS );
	Packet.WriteInt( 0, 512*8 );
	Packet.WriteBit( 1 );
	Relay.Send( Member, Port, Tag, Packet.GetData(), Packet.GetNumBytes() );
}

static INT RoomConnections()
{
	INT Count = 0;
	UNetDriver* Driver = GTestEngine->GLevel->NetDriver;
	for( INT i=0; i<Driver->ClientConnections.Num(); i++ )
		Count += !appStricmp( Driver->ClientConnections(i)->GetClass()->GetName(), TEXT("RoomConnection") );
	return Count;
}

static void TickAt( FLOAT Step )
{
	GStats.Clear();
	GCurrentTime += Step;
	GDeltaTime = Step;
	GTestEngine->Tick( Step );
}

static FString RoomCommand( const TCHAR* Cmd )
{
	FStringOutputDevice Out;
	GTestEngine->Exec( Cmd, Out );
	return FString( *Out );
}

// One hosted game from start to end, as each part needs the room of the part before
TEST( Room, HostsAGame )
{
	FTestRelay Relay;
	GConfig->SetString( TEXT("IpDrv.TcpNetDriver"), TEXT("RoomRelayUdp"), *FString::Printf( TEXT("127.0.0.1:%i"), Relay.Port ) );
	Travel( RoomURL );
	ASSERT_TRUE( WaitFor( [&]{ return !Relay.Code().empty(); } ) );
	EXPECT_EQ( "ABCDEB", Relay.Code() );

	// What the host sees, and what the menus and the web page ask for
	UNetDriver* Driver = GTestEngine->GLevel->NetDriver;
	EXPECT_TRUE( WaitFor( [&]{ return Driver->RoomCode()==TEXT("ABCDEB"); } ) );
	EXPECT_STREQ( "Room code: ABCDEB", TCHAR_TO_ANSI(*Driver->RoomStatus()) );
	FStringOutputDevice Out;
	EXPECT_TRUE( Driver->Exec( TEXT("ROOM CODE"), Out ) );
	EXPECT_STREQ( "ABCDEB", TCHAR_TO_ANSI(*Out) );

	// Only a host who says so is on the relay's public page
	RunGame( 0.2f );
	std::this_thread::sleep_for( std::chrono::milliseconds(1200) );
	RunGame( 0.2f );
	EXPECT_EQ( 0, Relay.Listings );
	RoomCommand( TEXT("ROOM LISTED 1") );
	EXPECT_TRUE( WaitFor( [&]{ return Driver->RoomStatus()==TEXT("Room code: ABCDEB (public)"); } ) ) << TCHAR_TO_ANSI(*Driver->RoomStatus());
	EXPECT_EQ( "UT2004", Relay.ListText( 0x08 ) );
	EXPECT_EQ( "DM-Rankin, DeathMatch", Relay.ListText( 0x09 ) );
	EXPECT_EQ( 1, Relay.ListFlags & 1 );
	EXPECT_EQ( GTestEngine->GLevel->GetLevelInfo()->Game->MaxPlayers, Relay.ListPlayers );
	RoomCommand( TEXT("ROOM LISTED 0") );
	EXPECT_TRUE( WaitFor( [&]{ return Relay.ListFlags==0 && Driver->RoomStatus()==TEXT("Room code: ABCDEB"); } ) );

	// Nothing tells the masters about it
	EXPECT_TRUE( GTestEngine->GLevel->NetDriver->IsPrivate() );
	for( INT i=0; i<GTestEngine->GLevel->Actors.Num(); i++ )
	{
		AActor* Actor = GTestEngine->GLevel->Actors(i);
		EXPECT_FALSE( Actor && !appStricmp( Actor->GetClass()->GetName(), TEXT("MasterServerUplink") ) );
	}

	// The ones that reach for the relay's own places are no players
	RunGame( 0.2f );
	SendFirstPacket( Relay, 254, 50000, "player 0" );
	SendFirstPacket( Relay, 1, 50000, "player 0" );
	Relay.Send( 2, 50000, "", "short", 5 );
	Relay.Send( 2, 50000, "player 0", "", 0 );
	EXPECT_FALSE( WaitFor( []{ return FindRoomConnection()!=NULL; }, 500 ) );

	SendFirstPacket( Relay, 2, 50000, "player 1" );
	ASSERT_TRUE( WaitFor( []{ return FindRoomConnection()!=NULL; } ) );
	UNetConnection* Player = FindRoomConnection();
	FString First = Player->LowLevelGetRemoteAddress();
	EXPECT_TRUE( First.Left(2)==TEXT("0.") && First.Right(8)==TEXT(".2:50000") ) << TCHAR_TO_ANSI(*First);

	// The code outlives the level and its driver, which take the player's connection along
	Travel( RoomURL );
	EXPECT_EQ( "ABCDEB", Relay.Code() );
	EXPECT_EQ( 1, Relay.Creates );
	EXPECT_TRUE( FindRoomConnection()==NULL );

	// So does the room a load that takes longer than the relay waits for a member
	INT Before = Relay.Keepalives;
	std::this_thread::sleep_for( std::chrono::milliseconds(3500) );
	EXPECT_GE( Relay.Keepalives-Before, 2 );

	SendFirstPacket( Relay, 2, 50001, "player 2" );
	ASSERT_TRUE( WaitFor( []{ return FindRoomConnection()!=NULL; } ) );
	Player = FindRoomConnection();
	Player->PassedChallenge = 1;

	// The relay gives a dropped player's address to the next one, who learns the port from what the server still sends there
	INT Received = Player->InPacketId;
	SendFirstPacket( Relay, 2, 50001, "player 3" );
	ASSERT_TRUE( WaitFor( []{ return RoomConnections()==2; } ) );
	EXPECT_EQ( Received, Player->InPacketId );

	// The player comes back with another address
	SendFirstPacket( Relay, 3, 50002, "player 2" );
	EXPECT_TRUE( WaitFor( [&]{ return Player->LowLevelGetRemoteAddress().Right(8)==TEXT(".3:50002"); } ) ) << TCHAR_TO_ANSI(*Player->LowLevelGetRemoteAddress());
	EXPECT_EQ( 2, RoomConnections() );
	Relay.Take( 3 );
	Player->SendAck( 1 );
	EXPECT_TRUE( WaitFor( [&]{ return !Relay.Take( 3 ).empty(); } ) );

	// The server's rate is at least 250000 for other players
	EXPECT_EQ( 60000, Player->MaxRate );
	Player->LastReceiveTime = Player->Driver->Time;
	Player->QueuedBytes = 1000000;
	for( INT i=0; i<30; i++ )
		TickAt( 1.f/30.f );
	EXPECT_NEAR( 940000, Player->QueuedBytes, 3000 );
	Player->QueuedBytes = 0;

	// A listen server at 240 frames a second has something for the player in each of them
	auto SentPackets = [&]( FLOAT Rate )
	{
		Player->LastReceiveTime = Player->Driver->Time;
		INT Id = Player->OutPacketId;
		for( INT i=0; i<(INT)Rate; i++ )
		{
			Player->SendAck( 1, 0 );
			Player->TimeSensitive = 1;
			TickAt( 1.f/Rate );
		}
		return Player->OutPacketId-Id;
	};
	EXPECT_NEAR( 60, SentPackets( 240.f ), 3 );
	EXPECT_NEAR( 60, SentPackets( 60.f ), 3 );
	EXPECT_NEAR( 30, SentPackets( 30.f ), 1 );

	// The next member to join may get the address, so a ban goes by the player's id alone
	{
		AGameInfo* Game = GTestEngine->GLevel->GetLevelInfo()->Game;
		// AccessControl has no C++ class
		UObject* Access = *(UObject**)&Game->AccessControl;
		UArrayProperty* Policies = FindField<UArrayProperty>( Access->GetClass(), TEXT("IPPolicies") );
		UArrayProperty* Banned = FindField<UArrayProperty>( Access->GetClass(), TEXT("BannedIDs") );
		ASSERT_TRUE( Policies && Banned );
		TArray<FString>& IPs = *(TArray<FString>*)((BYTE*)Access + Policies->Offset);
		TArray<FString>& IDs = *(TArray<FString>*)((BYTE*)Access + Banned->Offset);
		TArray<FString> OldIPs = IPs, OldIDs = IDs;
		UClass* BanList = UObject::StaticLoadClass( UObject::StaticClass(), NULL, TEXT("XAdminFix.BanList"), NULL, LOAD_NoWarn, NULL );
		ASSERT_TRUE( BanList );
		APlayerController* PC = ConstructObject<APlayerController>( APlayerController::StaticClass() );
		PC->PlayerReplicationInfo = ConstructObject<APlayerReplicationInfo>( APlayerReplicationInfo::StaticClass() );
		PC->XLevel = GTestEngine->GLevel;
		PC->Level = GTestEngine->GLevel->GetLevelInfo();
		PC->Player = Player;
		Player->CDKeyHash = TEXT("0123456789abcdef0123456789abcdef");
		struct { UObject* AC; APlayerController* C; UBOOL bSession; UBOOL Result; } Parms = { Access, PC, 0, 0 };
		UObject* Default = BanList->GetDefaultObject();
		Default->ProcessEvent( Default->FindFunctionChecked( FName(TEXT("Add")) ), &Parms );
		EXPECT_TRUE( Parms.Result );
		EXPECT_EQ( OldIPs.Num(), IPs.Num() );
		EXPECT_EQ( OldIDs.Num()+1, IDs.Num() );
		// All players without a CD key have this one, so there is nothing to ban
		Player->CDKeyHash = TEXT("");
		Default->ProcessEvent( Default->FindFunctionChecked( FName(TEXT("Add")) ), &Parms );
		EXPECT_FALSE( Parms.Result );
		EXPECT_EQ( OldIPs.Num(), IPs.Num() );
		EXPECT_EQ( OldIDs.Num()+1, IDs.Num() );
		PC->Player = NULL;
		IPs = OldIPs;
		IDs = OldIDs;
		Access->SaveConfig();
	}

	// The relay restarts. The players of the old room are gone, whoever has their addresses in the next is someone else.
	Relay.Forget = true;
	EXPECT_TRUE( WaitFor( [&]{ return Relay.Code()=="ABCDEC"; }, 10000 ) );
	EXPECT_TRUE( WaitFor( []{ return FindRoomConnection()==NULL; } ) );
	SendFirstPacket( Relay, 3, 50002, "player 4" );
	EXPECT_TRUE( WaitFor( []{ return FindRoomConnection()!=NULL; } ) );

	// So does the menu, whose level is not a server
	Before = Relay.Leaves;
	GTestEngine->GLevel->NetDriver->LeaveRoom();
	EXPECT_FALSE( GTestEngine->GLevel->NetDriver->IsPrivate() );
	EXPECT_TRUE( WaitFor( [&]{ return Relay.Leaves>Before; } ) );
	EXPECT_EQ( 0, GTestEngine->GLevel->NetDriver->RoomCode().Len() );
	EXPECT_EQ( 0, GTestEngine->GLevel->NetDriver->RoomStatus().Len() );
	GConfig->SetString( TEXT("IpDrv.TcpNetDriver"), TEXT("RoomRelayUdp"), TEXT("") );
	LeaveRoom();
	EXPECT_FALSE( GTestEngine->GLevel->NetDriver->IsPrivate() );
	Before = Relay.Keepalives;
	std::this_thread::sleep_for( std::chrono::milliseconds(2500) );
	EXPECT_EQ( Before, Relay.Keepalives );
}

// The engine stops at a driver that cannot listen, so a server without a relay goes on. It is still not listed.
TEST( Room, HostsWithoutARelay )
{
	Travel( RoomURL );
	ASSERT_TRUE( GTestEngine->GLevel->NetDriver );
	EXPECT_TRUE( GTestEngine->GLevel->NetDriver->IsPrivate() );
	// The host is told, or it would wait for players who cannot come
	EXPECT_NE( INDEX_NONE, GTestEngine->GLevel->NetDriver->RoomStatus().InStr( TEXT("no relay") ) );
	RunGame( 0.5f );
	LeaveRoom();
	EXPECT_FALSE( GTestEngine->GLevel->NetDriver->IsPrivate() );
}

// The menu shows its entries for rooms by these, and has no driver of its own to ask
TEST( Room, MenuCommands )
{
	EXPECT_EQ( 0, RoomCommand( TEXT("ROOM AVAILABLE") ).Len() );
	GConfig->SetString( TEXT("IpDrv.TcpNetDriver"), TEXT("RoomRelayUdp"), TEXT("127.0.0.1:9") );
	EXPECT_STREQ( "1", TCHAR_TO_ANSI(*RoomCommand( TEXT("ROOM AVAILABLE") )) );
	{
		// A server's script learns nothing of it
		FSandboxScope Sandbox( 1 );
		FStringOutputDevice Out;
		GSandboxExec( TEXT("ROOM AVAILABLE"), Out, GTestEngine, NULL );
		EXPECT_EQ( 0, FString( *Out ).Len() );
	}
	GConfig->SetString( TEXT("IpDrv.TcpNetDriver"), TEXT("RoomRelayUdp"), TEXT("") );
	EXPECT_EQ( 0, RoomCommand( TEXT("ROOM CODE") ).Len() );
	EXPECT_STREQ( "Not in a room", TCHAR_TO_ANSI(*RoomCommand( TEXT("ROOM") )) );
	EXPECT_STREQ( "0", TCHAR_TO_ANSI(*RoomCommand( TEXT("ROOM LISTED") )) );
	EXPECT_STREQ( "1", TCHAR_TO_ANSI(*RoomCommand( TEXT("ROOM LISTED 1") )) );
	EXPECT_STREQ( "0", TCHAR_TO_ANSI(*RoomCommand( TEXT("ROOM LISTED 0") )) );
	// A native build has no direct connections, so the menu has no box for them
	EXPECT_EQ( 0, RoomCommand( TEXT("ROOM DIRECT") ).Len() );
}
