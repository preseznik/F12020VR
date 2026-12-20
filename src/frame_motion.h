#pragma once
// Frame generation's motion (docs/research/frame-generation.md, frame_reprojection.h): the transforms between the eyes of
// the last real pair (B), the pair before (A) and the generated frame (G), in F1 2020's camera convention (row vectors,
// v_world = v_eye · E · W: E the eye's pose in the game camera's space, W the game camera's transform). Doubles, so the
// world's hundreds of metres cancel before the floats the shader gets. Game-independent.
#include "vr_math.h"
#include <array>
#include <cmath>

namespace f12020vr::framemotion {
using M4=std::array<double,16>;

inline M4 Identity() { return {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1}; }
inline M4 Multiply(const M4& a,const M4& b) {
    M4 out{};
    for(unsigned row=0;row<4;++row) for(unsigned column=0;column<4;++column)
        for(unsigned k=0;k<4;++k) out[row*4+column]+=a[row*4+k]*b[k*4+column];
    return out;
}
// A rigid (rotation + translation) row-vector transform's inverse.
inline M4 InverseRigid(const M4& m) {
    M4 out=Identity();
    for(unsigned row=0;row<3;++row) for(unsigned column=0;column<3;++column) out[row*4+column]=m[column*4+row];
    for(unsigned column=0;column<3;++column) {
        double sum{};
        for(unsigned k=0;k<3;++k) sum+=m[12+k]*out[k*4+column];
        out[12+column]=-sum;
    }
    return out;
}
// An affine transform whose 3×3 part may carry scale (the game's W): the general inverse of the 3×3 part.
inline M4 InverseAffine(const M4& m) {
    const double a=m[0],b=m[1],c=m[2],d=m[4],e=m[5],f=m[6],g=m[8],h=m[9],i=m[10];
    const double det=a*(e*i-f*h)-b*(d*i-f*g)+c*(d*h-e*g);
    if(!(std::fabs(det)>1e-12)) return Identity();
    M4 out=Identity();
    out[0]=(e*i-f*h)/det; out[1]=(c*h-b*i)/det; out[2]=(b*f-c*e)/det;
    out[4]=(f*g-d*i)/det; out[5]=(a*i-c*g)/det; out[6]=(c*d-a*f)/det;
    out[8]=(d*h-e*g)/det; out[9]=(b*g-a*h)/det; out[10]=(a*e-b*d)/det;
    for(unsigned column=0;column<3;++column) {
        double sum{};
        for(unsigned k=0;k<3;++k) sum+=m[12+k]*out[k*4+column];
        out[12+column]=-sum;
    }
    return out;
}
// E: an eye's pose (metres) as a row-vector transform, row i its i-th axis, the last row its position (eye_camera.h).
inline M4 FromPose(const XrPosef& pose) {
    const auto q=math::Normalize(pose.orientation);
    const XrVector3f axes[3]={math::Rotate(q,{1,0,0}),math::Rotate(q,{0,1,0}),math::Rotate(q,{0,0,1})};
    return {axes[0].x,axes[0].y,axes[0].z,0, axes[1].x,axes[1].y,axes[1].z,0, axes[2].x,axes[2].y,axes[2].z,0,
            pose.position.x,pose.position.y,pose.position.z,1};
}
inline M4 FromFloats(const float* m) { M4 out{}; for(unsigned i=0;i<16;++i) out[i]=m[i]; return out; }

// The camera's motion from A to B carried on by fraction t (B's motion again, scaled): W_G = L^t · W_B with
// L = W_B · W_A^-1, the motion in the camera's own frame. The rotation is scaled through its quaternion, the translation
// linearly (both small over a frame or two).
inline M4 Extrapolate(const M4& wA,const M4& wB,double t) {
    const M4 l=Multiply(wB,InverseAffine(wA));
    // L's rotation part (row vectors: rows are the rotated axes) as a quaternion, scaled by t.
    const double r00=l[0],r01=l[4],r02=l[8],r10=l[1],r11=l[5],r12=l[9],r20=l[2],r21=l[6],r22=l[10]; // column-vector R = Lᵀ
    double w=std::sqrt(std::fmax(0.0,1.0+r00+r11+r22))/2.0,x=std::sqrt(std::fmax(0.0,1.0+r00-r11-r22))/2.0,
           y=std::sqrt(std::fmax(0.0,1.0-r00+r11-r22))/2.0,z=std::sqrt(std::fmax(0.0,1.0-r00-r11+r22))/2.0;
    x=std::copysign(x,r21-r12); y=std::copysign(y,r02-r20); z=std::copysign(z,r10-r01);
    const double norm=std::sqrt(w*w+x*x+y*y+z*z);
    if(!(norm>0)) return wB;
    w/=norm; x/=norm; y/=norm; z/=norm;
    const double angle=2.0*std::atan2(std::sqrt(x*x+y*y+z*z),w);
    const double half=angle*t/2.0,axisNorm=std::sqrt(x*x+y*y+z*z);
    XrQuaternionf scaled{0,0,0,1};
    if(axisNorm>1e-12) {
        const double s=std::sin(half)/axisNorm;
        scaled={float(x*s),float(y*s),float(z*s),float(std::cos(half))};
    }
    M4 lt=FromPose({scaled,{float(l[12]*t),float(l[13]*t),float(l[14]*t)}});
    return Multiply(lt,wB);
}
}
