#version 450
#extension GL_GOOGLE_include_directive : require
// Visibility raster pass, vertex stage. Every object of one kind (pc.kind: 0 spheres and ships,
// 1 boxes, 2 room-edge beams) is instanced over every room copy in view (B.imgs, nearest first, so the
// depth test rejects most hidden copies early). Each instance is a camera-facing quad that covers the
// object's bounding sphere; the fragment stage ray-traces the exact shape inside it.
#include "common.glsl"

layout(location = 0) flat out ivec3 oObj;   // kind, object, image
layout(location = 1) flat out vec4 oBound;  // world centre of this copy, bounding radius

void cull() { gl_Position = vec4(2.0, 2.0, 2.0, 1.0); }

void main() {
    int obj = gl_InstanceIndex % pc.count, img = gl_InstanceIndex / pc.count;
    vec3 off = B.imgs[img].xyz;
    vec3 c;
    float r;
    if (pc.kind == 0) {
        c = B.spheres[obj].xyz;
        r = B.spheres[obj].w;
    } else if (pc.kind == 1) {
        c = B.boxes[obj * 2].xyz;
        r = length(B.boxes[obj * 2 + 1].xyz);
    } else {
        vec3 a = B.edges[obj * 2].xyz, b = B.edges[obj * 2 + 1].xyz;
        c = (a + b) * 0.5;
        r = length(b - a) * 0.5 + S.misc.x;
    }
    c = psxSnap(c + off);
    oObj = ivec3(pc.kind, obj, img);
    oBound = vec4(c, r);
    vec3 v = c - S.cam_pos.xyz;
    float d = length(v);
    if (d - r > S.sun.w) { cull(); return; }
    // the camera sits inside its own ship: that copy is skipped, all the others are drawn
    if (pc.kind == 0 && int(B.smat[obj].w) == 6 && d < r) { cull(); return; }
    vec3 F = S.cam_fwd.xyz, R = S.cam_right.xyz, U = S.cam_up.xyz;
    float zc = dot(v, F);
    if (zc < -r) { cull(); return; }
    float depth = clamp((d - r) / depthFar(), 0.0, 1.0);   // nothing on the object is nearer than d - r
    int vi = gl_VertexIndex;
    float near = 0.05;
#ifdef NEARPASS
    // Copies next to the camera: draw every object as its real bounding box and let the hardware clip
    // it at the near plane. This pipeline writes plain depth (no conservative-depth promise), so the
    // clip-space z can be an ordinary perspective depth.
    {
        vec3 X, Y, Z;
        if (pc.kind == 0) {
            X = R * r; Y = U * r; Z = F * r;
        } else if (pc.kind == 1) {
            vec3 hs = B.boxes[obj * 2 + 1].xyz;
            X = vec3(hs.x, 0, 0); Y = vec3(0, hs.y, 0); Z = vec3(0, 0, hs.z);
        } else {
            vec3 a = B.edges[obj * 2].xyz, b = B.edges[obj * 2 + 1].xyz;
            vec3 e = (b - a) * 0.5;
            float le = length(e), rr = S.misc.x;
            vec3 ax = e / max(le, 1e-6);
            vec3 p1 = normalize(cross(ax, abs(ax.y) < 0.9 ? vec3(0, 1, 0) : vec3(1, 0, 0)));
            X = ax * (le + rr); Y = p1 * rr; Z = cross(ax, p1) * rr;
        }
        // camera inside the box: cover the screen (rare: only for the object the camera is in)
        vec3 lc = vec3(dot(-v, X) / dot(X, X), dot(-v, Y) / dot(Y, Y), dot(-v, Z) / dot(Z, Z));
        if (all(lessThan(abs(lc), vec3(1.02)))) {
            if (vi >= 6) { cull(); return; }
            vec2 q2 = vec2((vi == 1 || vi == 2 || vi == 4) ? 1.0 : -1.0, (vi == 2 || vi == 4 || vi == 5) ? 1.0 : -1.0);
            gl_Position = vec4(q2, 0.0, 1.0);
            return;
        }
        int face = vi / 6, cc = vi % 6, axis = face >> 1;
        vec2 uv2 = vec2((cc == 1 || cc == 2 || cc == 4) ? 1.0 : -1.0, (cc == 2 || cc == 4 || cc == 5) ? 1.0 : -1.0);
        vec3 q = vec3(0);
        q[axis] = (face & 1) != 0 ? 1.0 : -1.0;
        q[(axis + 1) % 3] = uv2.x;
        q[(axis + 2) % 3] = uv2.y;
        vec3 p = v + X * q.x + Y * q.y + Z * q.z;
        float w = dot(p, F);
        gl_Position = vec4(dot(p, R) / S.cam_right.w, -dot(p, U) / S.cam_up.w, w - near, w);
        return;
    }
#endif
    if (pc.kind != 0) {
        // boxes and beams: their own (oriented) box, so thin and long shapes cover only their pixels
        vec3 X, Y, Z;
        if (pc.kind == 1) {
            vec3 hs = B.boxes[obj * 2 + 1].xyz;
            X = vec3(hs.x, 0, 0); Y = vec3(0, hs.y, 0); Z = vec3(0, 0, hs.z);
        } else {
            vec3 a = B.edges[obj * 2].xyz, b = B.edges[obj * 2 + 1].xyz;
            vec3 e = (b - a) * 0.5;
            float le = length(e), rr = S.misc.x;
            vec3 ax = e / max(le, 1e-6);
            vec3 p1 = normalize(cross(ax, abs(ax.y) < 0.9 ? vec3(0, 1, 0) : vec3(1, 0, 0)));
            X = ax * (le + rr); Y = p1 * rr; Z = cross(ax, p1) * rr;
        }
        float minW = 1e30;
        for (int k = 0; k < 8; k++) {
            vec3 q = vec3((k & 1) != 0 ? 1.0 : -1.0, (k & 2) != 0 ? 1.0 : -1.0, (k & 4) != 0 ? 1.0 : -1.0);
            minW = min(minW, dot(v + X * q.x + Y * q.y + Z * q.z, F));
        }
        if (minW < near) {
            // reaches behind the camera: cover the screen with the first two triangles
            if (vi >= 6) { cull(); return; }
            vec2 q2 = vec2((vi == 1 || vi == 2 || vi == 4) ? 1.0 : -1.0, (vi == 2 || vi == 4 || vi == 5) ? 1.0 : -1.0);
            gl_Position = vec4(q2, depth, 1.0);
            return;
        }
        int face = vi / 6, cc = vi % 6, axis = face >> 1;
        vec2 uv2 = vec2((cc == 1 || cc == 2 || cc == 4) ? 1.0 : -1.0, (cc == 2 || cc == 4 || cc == 5) ? 1.0 : -1.0);
        vec3 q = vec3(0);
        q[axis] = (face & 1) != 0 ? 1.0 : -1.0;
        q[(axis + 1) % 3] = uv2.x;
        q[(axis + 2) % 3] = uv2.y;
        vec3 p = v + X * q.x + Y * q.y + Z * q.z;
        float w = dot(p, F);
        gl_Position = vec4(dot(p, R) / S.cam_right.w, -dot(p, U) / S.cam_up.w, depth * w, w);
        return;
    }
    if (vi >= 6) { cull(); return; }
    vec2 q = vec2((vi == 1 || vi == 2 || vi == 4) ? 1.0 : -1.0, (vi == 2 || vi == 4 || vi == 5) ? 1.0 : -1.0);
    if (d < r * 1.02 + near || zc - r < near) {
        // too close for a tight quad: cover the screen
        gl_Position = vec4(q, depth, 1.0);
        return;
    }
    // quad through the centre, perpendicular to the view line, wide enough for the silhouette cone
    vec3 dir = v / d;
    vec3 ax = normalize(cross(dir, abs(dir.y) < 0.9 ? vec3(0, 1, 0) : vec3(1, 0, 0)));
    vec3 ay = cross(dir, ax);
    float s = r * d / sqrt(max(d * d - r * r, 1e-6));
    vec3 p = v + (ax * q.x + ay * q.y) * s;
    float w = dot(p, F);
    if (w < near) { gl_Position = vec4(q, depth, 1.0); return; }
    float x = dot(p, R) / S.cam_right.w, y = -dot(p, U) / S.cam_up.w;
    gl_Position = vec4(x, y, depth * w, w);
}
