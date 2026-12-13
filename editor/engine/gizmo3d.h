// gizmo3d.h: the 3D transform gizmo's geometry, picking and drags (Replay's editor/tgizmo.h), worked out in 3D
// through a camera's picture: a move follows the mouse exactly under perspective (the nearest point of an axis to each
// ray, or where the ray meets a plane), its size the same on screen wherever the node is, the rings round on screen
// at any angle. No world, no editor: draw2d draws it, the editor drags it, the tests check its numbers.
//
// "Screen" is any 2D space the caller wants (the target's pixels, draw2d's units): gz_cam maps the camera's picture
// into it; `unit` is screen units a point (the gizmo's sizes are in points).
#pragma once
#include "draw3d.h"

enum { GZ_MOVE, GZ_ROTATE, GZ_SCALE };    // (DRAW2D_MOVE, DRAW2D_ROTATE, DRAW2D_SCALE)
// its parts: an axis (arrow, ring, box), the middle box (Move: in the plane facing the camera; Scale: evenly), the outer
// ring (Rotate: about the line to the camera), the plane squares (Move: in the plane facing axis x, y, z)
enum { GZ_NONE, GZ_X, GZ_Y, GZ_Z, GZ_FREE, GZ_VIEW, GZ_PX, GZ_PY, GZ_PZ };

// sizes in points: the arrows, the rings' radius, an arrow's box (half its side), the outer ring (times the rings'),
// Scale's middle box (half its side); the plane squares, from / to along both their axes (a share of an arrow)
#define GZ_LEN   70.0f
#define GZ_RING  55.0f
#define GZ_BOX    5.0f
#define GZ_VRING  1.25f
#define GZ_SBOX   8.0f
#define GZ_P0     0.22f
#define GZ_P1     0.42f
#define GZ_RINGN 49                       // (points round a ring, the first again at the end)

// snap steps (Snap's button: 0..3; turns 0..9): metres, degrees, scale; a 2D move's (units)
#define GZ_SNAP_DEGN 10
extern const float GZ_SNAP_M[4], GZ_SNAP_DEG[GZ_SNAP_DEGN], GZ_SNAP_S[4], GZ_SNAP_M2[4];

// a camera3d's picture on screen: its camera, and the picture (units, x right, y down, its middle 0, 0) to screen:
// sx = m[0] x + m[1] y + m[2], sy = m[3] x + m[4] y + m[5]
typedef struct gz_cam { cam3d c; float m[6]; } gz_cam;
bool gz_project(const gz_cam *, vec3 p, float out[2]);                      // false: behind the eye
bool gz_ray(const gz_cam *, float sx, float sy, vec3 *o, vec3 *d);          // the ray through a screen point (d: unit)

// where it is on screen and its axes there: o; axis k's unit direction (dir[k]) and its length there (len[k], 0..1 of
// GZ_LEN times g: shorter seen end-on, 0 when it can't be seen); its world direction (wax: the camera's space; the
// world's axes, or with `local` / Scale the node's own); p: its place (the camera's space); ppm: screen units a metre
// there; g: its size, 1, smaller only where it would reach the camera
typedef struct gz_view {
    float o[2], dir[3][2], len[3];
    vec3 p, wax[3];
    float ppm, dist, g, unit;
    int mode;
    bool ok;
} gz_view;
// M: the node's matrix (the camera's space); at: where the gizmo is (its place, or several selected's middle)
gz_view gz_view_of(const gz_cam *, mat4 M, vec3 at, int mode, bool local, float unit);
// axis a's ring on screen, n points round (n <= GZ_RINGN); front[k]: that point on the half toward the eye -> how many
int gz_ring(const gz_cam *, const gz_view *, int a, float (*pts)[2], bool *front, int n);
// the plane square facing axis n: where a screen point falls in its two axes' lengths; false: seen edge-on
bool gz_plane_at(const gz_view *, int n, float sx, float sy, float *s, float *t);
int gz_hit(const gz_cam *, const gz_view *, float sx, float sy);            // -> GZ_* (GZ_NONE: none)

// a drag: the part, where it began, the first ray, the gizmo's place then, the outer ring's axis
typedef struct gz_drag { int part, mode; float from[2]; vec3 o0, d0, p0, vax; float s0; } gz_drag;
gz_drag gz_begin(const gz_cam *, const gz_view *, int part, float sx, float sy);
// what the drag has done since it began, in the camera's space: Move: by `move`; Rotate: `angle` round `axis`;
// Scale: times `factor` along axis `scale_axis` (its own, 0..2) or evenly (-1). snap: the step (snap_i) applied
typedef struct gz_change { int mode; vec3 move, axis; float angle, factor; int scale_axis; } gz_change;
bool gz_change_of(const gz_cam *, const gz_view *, const gz_drag *, float sx, float sy, bool snap, int snap_i, gz_change *out);
// a transform3d (x y z, rx ry rz, s, sx sy sz) as it began, changed so: P its parent's matrix (the camera's space),
// center: the middle several turn and scale round (NULL: round itself); its angles the nearest to where they were
void gz_apply(const gz_change *, mat4 P, const float from[10], const vec3 *center, float out[10]);
// a turn as rx ry rz (R = Ry Rx Rz, m4_trs's), the nearer of the two equivalent sets to `near` (no flips)
vec3 gz_angles(mat4 R, vec3 near);

// the ground grid (y = 0) round a point (its x, z: rounded): 1 m lines, every 5th brighter, fading out by 12 m, the
// x axis red, z blue; in pieces of 1 m (a line partly behind the eye). -> how many (at most 2 * 25 * 24)
typedef struct gz_line { vec3 a, b; uint8_t rgba[4]; } gz_line;
int gz_grid(vec3 around, gz_line *out, int cap);
