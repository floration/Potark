#version 450
#extension GL_GOOGLE_include_directive : require
// Visibility raster pass, fragment stage: exact ray test against the one object copy this quad
// stands for. Writes the hit distance as depth (never nearer than the quad's conservative depth, so
// early depth testing stays on) and records which object image was hit.
#include "common.glsl"

layout(location = 0) flat in ivec3 oObj;
layout(location = 1) flat in vec4 oBound;
layout(location = 0) out uvec2 vis;
#ifndef NEARPASS
layout(depth_greater) out float gl_FragDepth;
#endif

void main() {
    vec3 ro = S.cam_pos.xyz;
    vec3 rd = pixelRay(gl_FragCoord.xy / S.res.xy);
    vec3 c = oBound.xyz;
    float t = -1.0;
    vec3 n;
    int kind = oObj.x, obj = oObj.y;
    if (kind == 0) {
        if (int(B.smat[obj].w) == 6) {
            if (iSphere(ro, rd, c, oBound.w) < 0.0) discard;
            float part;
            t = iShip(ro, rd, c, B.sext[obj], n, part);
        } else {
            t = iSphere(ro, rd, c, oBound.w);
        }
    } else if (kind == 1) {
        t = iBox(ro, rd, c, B.boxes[obj * 2 + 1].xyz, n);
    } else {
        vec3 off = c - (B.edges[obj * 2].xyz + B.edges[obj * 2 + 1].xyz) * 0.5;
        t = iCapsule(ro, rd, B.edges[obj * 2].xyz + off, B.edges[obj * 2 + 1].xyz + off, S.misc.x, n);
    }
    if (t <= 1e-3 || t > S.sun.w) discard;
    gl_FragDepth = t / depthFar();
    vis = uvec2(floatBitsToUint(t), (uint(kind) << 30) | (uint(obj) << 20) | uint(oObj.z));
}
