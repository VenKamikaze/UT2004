if(EMSCRIPTEN)
  set(IPDRV_WEBRTC WebRtc.cpp)
elseif(USE_MBEDTLS)
  set(IPDRV_WEBRTC WebRtc.cpp WebRtcCertMbedTls.cpp)
else()
  set(IPDRV_WEBRTC WebRtc.cpp WebRtcCertOpenSsl.cpp)
endif()
ut_module(IpDrv SHARED
  SOURCES AssetDownload.cpp HTTPDownload.cpp InternetLink.cpp IpDrv.cpp MasterServerClient.cpp
          MasterServerUplink.cpp PackageServer.cpp TcpLink.cpp TcpNetDriver.cpp UCompressCommandlet.cpp
          UdpLink.cpp UnIpDrvNative.cpp UnSocket.cpp WebMaster.cpp ${IPDRV_WEBRTC} WebRtcCommon.cpp Room.cpp
  PCH UnIpDrv.h IpDrv.cpp
  NOPCH AssetDownload.cpp HTTPDownload.cpp PackageServer.cpp TcpNetDriver.cpp WebMaster.cpp ${IPDRV_WEBRTC} WebRtcCommon.cpp Room.cpp
  DEPS Engine $<$<PLATFORM_ID:Windows>:ws2_32>)
find_package(nlohmann_json CONFIG REQUIRED)
target_link_libraries(IpDrv PRIVATE nlohmann_json::nlohmann_json Http)
set(UT_UPDATE_URL "https://github.com/K-Adam/UT2004/releases" CACHE STRING "Where the update note in the server browser sends the player")
set_property(SOURCE Src/WebMaster.cpp APPEND PROPERTY COMPILE_DEFINITIONS UT_VERSION="${UT_VERSION}" UT_UPDATE_URL="${UT_UPDATE_URL}")
if(EMSCRIPTEN)
  # Browsers have no UDP, they join and host through their own WebRTC. This gives it libdatachannel's interface.
  # By hash so a moved branch cannot change what gets built.
  include(FetchContent)
  FetchContent_Declare(datachannel-wasm
    GIT_REPOSITORY https://github.com/K-Adam/datachannel-wasm.git
    GIT_TAG df96aaa369a4bee0bbed1da1e1fe0086aa1c3bc9)
  FetchContent_MakeAvailable(datachannel-wasm)
  target_link_libraries(IpDrv PRIVATE datachannel-wasm)
else()
  if(USE_MBEDTLS)
    set(IPDRV_TLS MbedTLS::MbedTLS)
  else()
    find_package(OpenSSL REQUIRED)
    set(IPDRV_TLS OpenSSL::Crypto)
  endif()
  if(VCPKG_TOOLCHAIN)
    find_package(LibDataChannel CONFIG REQUIRED)
    set(IPDRV_DATACHANNEL LibDataChannel::LibDataChannel)
  else()
    # No distribution packages libdatachannel, so the release vcpkg uses is built static with the dependencies its submodules pin.
    set(BUILD_SHARED_LIBS OFF)
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
    set(NO_MEDIA ON)
    set(NO_EXAMPLES ON)
    set(NO_TESTS ON)
    # v0.24.7 as in ports/libdatachannel, by hash so a moved tag cannot change what gets built. libjuice is a submodule here.
    ut_fetch(libdatachannel https://github.com/paullouisageneau/libdatachannel.git 800e849a1ede5667caaf8f6caa1eb21e4906dd87
      PATCHES deps/libjuice ${CMAKE_SOURCE_DIR}/ports/libjuice/zero-tiebreaker.patch
              deps/libjuice ${CMAKE_SOURCE_DIR}/ports/libjuice/switch.patch
              deps/usrsctp ${CMAKE_SOURCE_DIR}/ports/usrsctp/switch-random.patch
              . ${CMAKE_SOURCE_DIR}/ports/libdatachannel/newlib.patch
              . ${CMAKE_SOURCE_DIR}/ports/libdatachannel/url-regex.patch
              . ${CMAKE_SOURCE_DIR}/ports/libdatachannel/ws-ca-pem.patch
              . ${CMAKE_SOURCE_DIR}/ports/libdatachannel/ws-windows-verify.patch)
    set(IPDRV_DATACHANNEL datachannel)
  endif()
  target_link_libraries(IpDrv PRIVATE ${IPDRV_DATACHANNEL} ${IPDRV_TLS})
endif()
if(UT_VNET)
  # Rooms on a relay, see doco/01-vnet-rooms.md. This is vnet v0.6.0, by hash so a moved tag cannot change what gets built.
  set(CMAKE_POSITION_INDEPENDENT_CODE ON)
  ut_fetch(vnet https://github.com/VenKamikaze/vnet.git 6f89282a0740d84213bb7e5fc1eca7319af8a587)
  target_link_libraries(IpDrv PRIVATE vnet::vnet)
  if(NINTENDO_SWITCH)
    # vnet is strict C11, for which libnx hides its IPv6 types
    target_compile_definitions(vnet PRIVATE _DEFAULT_SOURCE)
  endif()
  # The relay for players who set none in their ini. The menus for rooms only show with one of the two.
  set(UT_ROOM_RELAY "" CACHE STRING "The rooms' relay for browsers, as wss://relay.example.org/vnet")
  set(UT_ROOM_RELAY_WT "" CACHE STRING "The same relay over WebTransport, as https://relay.example.org/vnet, optional")
  set(UT_ROOM_RELAY_UDP "" CACHE STRING "The rooms' relay for every other platform, as relay.example.org:7777")
  set_property(SOURCE Src/Room.cpp APPEND PROPERTY COMPILE_DEFINITIONS UT_VNET=1
    UT_ROOM_RELAY="${UT_ROOM_RELAY}" UT_ROOM_RELAY_WT="${UT_ROOM_RELAY_WT}" UT_ROOM_RELAY_UDP="${UT_ROOM_RELAY_UDP}")
endif()
