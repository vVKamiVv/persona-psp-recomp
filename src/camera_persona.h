/* The first-person dungeon's camera between two game frames, for the GPU
 * renderer's frames in between (docs/research.md, items 34 and 42). */
#ifndef CAMERA_PERSONA_H
#define CAMERA_PERSONA_H

/* bpr_backend_camera's hooks: capture on the game's thread as a frame is
 * shown, move on the window's for t game frames later. */
int persona_camera_capture(void *state);
int persona_camera_move(const void *state, float t, float from[12], float to[12]);

#endif
