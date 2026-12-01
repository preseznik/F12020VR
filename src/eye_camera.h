#pragma once
#include "vr_math.h"
#include <cmath>
#include <cstring>

// One headset eye expressed in F1 2020's own camera model (docs/research/render-boundary.md), so that the engine
// derives the projection, the view, g_scene and the shadow cascades from it itself:
// - the set-camera command's world matrix is the camera's transform, row vectors (v_world = v_camera · W), in a view
//   space that looks down -Z with +Y up (153aed0 writes m23 = -1), as OpenXR's;
// - the projection is off-axis (153aed0): m00 = 2/width, m11 = 2/height, m20/m21 = the projection offsets, with the
//   window centre at (0,0,1) and the eye at the origin.
namespace f12020vr::eyecamera {
// Camera parameter block offsets (153a860's asserts), in floats.
constexpr unsigned Perspective=0x24/4,Width=0x34/4,Height=0x38/4,CenterX=0x3c/4,CenterY=0x40/4,CenterZ=0x44/4,
    OriginX=0x48/4,OriginY=0x4c/4,OriginZ=0x50/4,OffsetX=0x54/4,OffsetY=0x58/4,EyeSeparation=0,ParameterFloats=0x70/4;

// A perspective camera with the default window: what the main scene camera is expected to be.
inline bool PlainPerspective(const float* p) noexcept {
    return p && p[Perspective]==1.f && p[CenterX]==0.f && p[CenterY]==0.f && p[CenterZ]==1.f && p[OriginX]==0.f &&
           p[OriginY]==0.f && p[OriginZ]==0.f && p[Width]>0.f && p[Height]>0.f && std::isfinite(p[Width]) && std::isfinite(p[Height]);
}

// The eye's asymmetric field of view in the parameter block; near/far, depth mapping and everything else stay.
inline bool ApplyFov(float* p,XrFovf fov) noexcept {
    if(!PlainPerspective(p) || !math::ValidFov(fov)) return false;
    const float l=std::tan(fov.angleLeft),r=std::tan(fov.angleRight),d=std::tan(fov.angleDown),u=std::tan(fov.angleUp);
    p[Width]=r-l; p[Height]=u-d;
    p[OffsetX]=(r+l)/(r-l); p[OffsetY]=(u+d)/(u-d);
    return true;
}

// W' = E · W: the eye pose (relative to the recentered head reference, metres) applied in the camera's own space.
// unitsPerMetre scales the position offset into game units. Returns false and leaves W unchanged on bad input.
inline bool ApplyPose(float* world,const XrPosef& eye,float unitsPerMetre=1.f) noexcept {
    try {
        if(!world || !math::Finite(eye.position) || !std::isfinite(unitsPerMetre)) return false;
        for(unsigned i=0;i<16;++i) if(!std::isfinite(world[i])) return false;
        if(world[3]!=0.f || world[7]!=0.f || world[11]!=0.f || world[15]!=1.f) return false; // affine only
        const auto q=math::Normalize(eye.orientation);
        // Row-vector rotation: row i is the eye's i-th axis in camera space.
        const XrVector3f axes[3]={math::Rotate(q,{1,0,0}),math::Rotate(q,{0,1,0}),math::Rotate(q,{0,0,1})};
        float e[16]={axes[0].x,axes[0].y,axes[0].z,0, axes[1].x,axes[1].y,axes[1].z,0, axes[2].x,axes[2].y,axes[2].z,0,
                     eye.position.x*unitsPerMetre,eye.position.y*unitsPerMetre,eye.position.z*unitsPerMetre,1};
        float out[16]{};
        for(unsigned row=0;row<4;++row)
            for(unsigned column=0;column<4;++column)
                for(unsigned k=0;k<4;++k) out[row*4+column]+=e[row*4+k]*world[k*4+column];
        for(float value:out) if(!std::isfinite(value)) return false;
        std::memcpy(world,out,sizeof(out));
        return true;
    } catch(...) { return false; }
}

// 153aed0's projection for a plain perspective block, for tests: returns ndc x and y of a view-space point.
inline void Project(const float* p,XrVector3f v,float& x,float& y) noexcept {
    const float m00=2.f/p[Width],m11=2.f/p[Height],w=-v.z;
    x=(v.x*m00+v.z*p[OffsetX])/w; y=(v.y*m11+v.z*p[OffsetY])/w;
}
}
