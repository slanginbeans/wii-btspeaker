#include <math.h>

#include "camera.h"

static void normalize(float v[3])
{
	float len = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
	if (len > 0) { v[0] /= len; v[1] /= len; v[2] /= len; }
}

void camera_look_at(float m[3][4], const float eye[3], const float target[3])
{
	float back[3] = { eye[0] - target[0], eye[1] - target[1], eye[2] - target[2] };
	normalize(back);
	float right[3] = { back[2], 0, -back[0] };          /* up x back */
	normalize(right);
	float up[3] = {
		back[1] * right[2] - back[2] * right[1],
		back[2] * right[0] - back[0] * right[2],
		back[0] * right[1] - back[1] * right[0],
	};
	const float *rows[3] = { right, up, back };
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++) m[i][j] = rows[i][j];
		m[i][3] = -(rows[i][0] * eye[0] + rows[i][1] * eye[1] + rows[i][2] * eye[2]);
	}
}

void camera_rotate(float out[3][4], float view[3][4], float yaw, float pitch)
{
	float cy = cosf(yaw), sy = sinf(yaw), cx = cosf(pitch), sx = sinf(pitch);
	float r[3][3] = {
		{ cy, 0, sy },
		{ sx * sy, cx, -sx * cy },
		{ -cx * sy, sx, cx * cy },
	};
	for (int i = 0; i < 3; i++) {
		for (int j = 0; j < 3; j++)
			out[i][j] = view[i][0] * r[0][j] + view[i][1] * r[1][j] + view[i][2] * r[2][j];
		out[i][3] = view[i][3];
	}
}
