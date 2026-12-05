#pragma once
#include <stdint.h>
struct PlayerCmd;

enum ClientState { CL_OFF, CL_CONNECTING, CL_PLAYING, CL_FULL, CL_LOST };

bool client_start(const char *hostPort, const char *name);
void client_stop();
// Call once per frame. cmd is the local player's command for this frame (or NULL when not playing).
void client_frame(const PlayerCmd *cmd);
ClientState client_state();
uint32_t client_next_seq();
float client_pending_dt();
void client_vote_map(int map);  // time not yet simulated for the local player (camera extrapolation)
