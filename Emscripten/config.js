// Settings of a deployed page. Edit the copy in the folder that is served, not this file or the one in build/web, which
// every build writes again. Keep your copy when you deploy a new version.
//
//   relay   The vnet relay for rooms (README.md, Rooms) as its WebSocket URL: wss://relay.example.org/vnet, or
//           ws://host:port/vnet on a page without HTTPS. With wss: the game also tries WebTransport at the https: address
//           of the same name first. '' offers no rooms. The page has to be built with -DUT_VNET=ON.
//           Nothing in the page address and no setting in the game can change a relay that is named here.
//           Everyone who can open the page can read this file.
window.UT2004_CONFIG = {
  relay: '',
};
