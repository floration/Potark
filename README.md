# Potark

An instagib arena shooter with full six-degrees-of-freedom flight inside **one cube that wraps**.
Fly out of the top face and you come back in through the bottom. The renderer shows the cube tiled
about ten cubes in every direction, so you see endless copies of the arena, the players, and the
spiral-riding spheres. Only the real cube has hitboxes: everything you see in the copies is that same
cube seen through its own walls.

Style: classic Bryce 3D renders, with chrome and glossy spheres, checkerboard decks, veined marble,
floating terrain rocks with grass and snow, and a gradient sky with soft cumulus and haze. It is all
drawn by a Vulkan ray tracer: primary visibility is rasterized as exact ray-traced impostors (one instance per
object per room copy in view), and shadows and mirror reflections walk a wrapped occupancy grid.

No libraries except Vulkan and what the OS ships: Win32/winmm/Winsock on Windows; Xlib, ALSA and BSD
sockets on Linux (Xlib, Vulkan and ALSA are loaded with `dlopen`, so no -dev packages are needed).
The math, font, audio synth and networking are all in this repo.

## Maps

The room can be any shape whose copies fill space: the play space is space modulo a lattice and the room is
the lattice's Voronoi cell, so the shape follows from the lattice (`src/lattice.cpp` computes the faces and
edges and draws the edges as beams). Seven maps, one per shape (`src/maps.cpp`):

| map | room |
|---|---|
| Cube | 64 cube |
| Colossus | 96 cube |
| Hall | 112 x 48 x 64 box with an endless runway |
| Hive | hexagonal prism (honeycomb of copies) |
| Garnet | rhombic dodecahedron (FCC lattice) |
| Spire | elongated dodecahedron (stretched FCC) |
| Kelvin | truncated octahedron (BCC lattice) |

Pick one on the main menu for local play. The dedicated server rotates maps after every match
(`-map N` picks the first, `-norotate` stays on it).

## Looks

Players are eyeballs that look where they aim, with the iris in the player's colour. Settings > Style
switches between **Bryce** (the default: ray-traced shadows and mirrors) and **PSX**: exactly 640x360
shown at the largest whole-number scale with nearest-neighbour pixels, vertex snapping (object
positions snap to the pixel grid and wobble), affine texture mapping on box faces, flat-shaded
facets, no ray-traced mirrors or shadows, and 15-bit colour with ordered dithering. The Cube map has a
checkerboard test cube at its centre.

## Rails and wrapping

A rail is hitscan. When it reaches a face of the cube, it is re-cast from the matching point on the
opposite face with the same direction, all in the same frame. It stops when it hits a player or solid
map geometry, or when it has travelled the visible tiling range (10 cubes). Nothing beyond that range
is drawn, so nothing there can have been aimed at, and the shot can never loop forever. So aiming at
a copy of a player works: the rail wraps until it reaches them. The kill feed says how many walls the
rail went through.

Rail trails are drawn **once**, along the shot's true path from the shooter's nearest copy, and fade
fast. That way they don't repeat in every tile. F3 turns them off.

## Controls

| | |
|---|---|
| Mouse | look (pitch and yaw in your own frame) |
| W A S D | thrust forward, left, back, right |
| Space / Ctrl (or C) | thrust up / down |
| Q / E | roll |
| Shift | boost (1.6 s cooldown) |
| Left mouse | fire the rail (1.1 s reload, shown by the ring around the crosshair) |
| Right mouse | zoom |
| Tab | scores |
| F1 | FPS counter, F2 quality (50 / 75 / 100 / 150% supersampled), F3 rail trails, F11 or Alt+Enter fullscreen |
| Esc | pause menu (resume, settings, main menu, quit) |

The first player to 15 frags wins the match, and a new one starts.

The game opens on a main menu (Play Local, Play Online, Settings, Quit) over a live bot match. Settings
(FOV, sensitivity, quality, bots, bot skill, rail trails, volume, fullscreen) and the last server and name
are saved to `potark.cfg` next to where the game is started. `-local` or `-connect` skip the menu.

## Build

Windows (MinGW-w64 g++ and the Vulkan SDK's `glslc`):

```
build.bat
build\Potark.exe
```

Linux (g++, `glslc` and the Vulkan headers):

```
./build.sh
./build/potark
```

Useful options: `-bots N`, `-skill 0..1`, `-fov 120`, `-sens 0.0011`, `-scale 0.5..2`, `-vsync`,
`-w W -h H`. Testing helpers: `-smoke SEC` runs with bots and prints the frame rate, and
`-shot out.bmp -frames N -pos x y z -look x y z` renders off-screen and saves a screenshot.

## Multiplayer

The dedicated server is headless and needs only a C++17 compiler:

```
./build_server.sh                      # Linux: build/potark_server
build/potark_server -port 27600
```

On Windows, `build.bat` also builds `build\PotarkServer.exe`. Join with:

```
Potark.exe -connect host[:port] -name YourName
```

The server simulates at 60 Hz and sends snapshots at 30 Hz over UDP (default port 27600). Clients
predict their own flight and reconcile against the server. Other players are interpolated about 80 ms
behind. Rails are lag-compensated: the server rewinds everyone else to the moment the shooter was
looking at. Bots fill empty slots and step aside when people join. `tools/potark-server.service`
is a systemd unit for a Linux box.

## Code map

| file | what |
|---|---|
| `src/platform_win32.cpp`, `src/platform_x11.cpp` | window, raw mouse, keys, timing, audio output |
| `src/vkr.cpp` | Vulkan setup, one full-screen pass, blit to the swapchain, BMP screenshots |
| `shaders/vis.vert`, `shaders/vis.frag` | visibility pass: every room copy in view drawn as instanced, exactly ray-traced impostors with depth testing |
| `shaders/scene.frag`, `shaders/common.glsl` | shading pass: rebuilds the visible hit, Bryce materials, sky, fog; shadows and mirror reflections walk the wrapped grid; trails, HUD text |
| `src/game.cpp` | map, moving spheres, wrapped ray casts, collision, rails, bots |
| `src/main.cpp` | main loop, camera, HUD layout, scene upload and occupancy grid |
| `src/server.cpp`, `src/client.cpp`, `src/net.cpp`, `src/proto.h` | networking |
| `src/audio.cpp` | procedural sound effects and ambient pad |
