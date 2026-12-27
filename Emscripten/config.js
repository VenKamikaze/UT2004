// Settings of a deployed page. Edit the copy in the folder that is served, not this file or the one in build/web, which
// every build writes again. Keep your copy when you deploy a new version.
//
//   relay   The vnet relay for rooms (README.md, Rooms) as its WebSocket URL: wss://relay.example.org/vnet, or
//           ws://host:port/vnet on a page without HTTPS. With wss: the game also tries WebTransport at the https: address
//           of the same name first. '' offers no rooms. The page has to be built with -DUT_VNET=ON.
//           Nothing in the page address and no setting in the game can change a relay that is named here.
//
//   content The folder the page downloads the game content from, relative to the page ('content/') or as a full URL. It
//           holds the folders Animations, Maps, Music, Sounds, StaticMeshes and Textures and the list files.json, which
//           Emscripten/content_list.py writes. Another origin has to send CORS headers. '' takes assets.ut2004.dev, which
//           only serves the page at ut2004.dev, so any other site then asks for a zip of a retail install.
//           The content belongs to Epic Games, so do not leave the folder open to the public.
//
// Everyone who can open the page can read this file.
window.UT2004_CONFIG = {
  relay: '',
  content: '',
};
