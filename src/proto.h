// Potark network protocol (UDP, little-endian, unversioned fields after the header).
//
// client -> server
//   HELLO  name[16]
//   CMDS   viewTick u32, count u8, count x {seq u32, dt f32, rot 4xf32, buttons u8}
//          (every unacknowledged command is resent until the server acks it, so loss only adds delay)
//   BYE
//   VOTE   map u8   (vote to change the map; a majority of the humans switches it at once)
// server -> client
//   WELCOME slot u8, tick u32, map u8
//   FULL
//   SNAP   tick u32, map u8, ackSeq u32, matchOver f32, winner[16], n u8, n x player, m u8, m x shot event
//   TEXT   text[64] (announcements for the kill feed)
//   INFO   n u8, n x {id u8, bot u8, name[16], color 3xf32}
//
// The server simulates at 60 Hz, sends snapshots at 30 Hz and resolves rails with lag compensation:
// other players are rewound to the tick the client was rendering (viewTick).
#pragma once
#include <stdint.h>

static const uint32_t PROTO_MAGIC = 0x324B5450;  // "PTK2" (adds the map id)
static const uint16_t DEFAULT_PORT = 27600;
static const int TICK_HZ = 60;
static const int SNAP_EVERY = 2;      // ticks per snapshot
static const int INTERP_TICKS = 5;    // how far behind the newest snapshot remote players are drawn

enum MsgType : uint8_t { MSG_HELLO = 1, MSG_WELCOME, MSG_CMDS, MSG_SNAP, MSG_INFO, MSG_BYE, MSG_FULL, MSG_VOTE, MSG_TEXT };

enum PlayerFlags : uint8_t { PF_ACTIVE = 1, PF_ALIVE = 2, PF_BOT = 4 };
