/*
 * Camera matrices in plain C. libogc's versions use paired-single instructions,
 * which produced garbage here while Bluetooth audio was streaming.
 */
#ifndef CAMERA_H
#define CAMERA_H

/* A 3x4 matrix, laid out like libogc's Mtx. Y is up. */
void camera_look_at(float m[3][4], const float eye[3], const float target[3]);

/* out = view * rotate_x(pitch) * rotate_y(yaw) */
void camera_rotate(float out[3][4], float view[3][4], float yaw, float pitch);

#endif
