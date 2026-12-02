#pragma once
#include "vr_math.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>

// Both eyes from one game frame (ProJict 67f01b81): the right eye's camera constants derived from the left eye's, as
// the game wrote them for the frame it rendered with the left eye's camera.
//
// g_scene (cbuffer b4, 4128 bytes, docs/research/camera-constants.md) starts with two SceneView blocks of 1216 bytes,
// the view at +0 and the previous frame's at +1216. Matrices are row_major with row vectors (v' = v · M); view space looks
// down -Z with +Y up, as OpenXR's (eye_camera.h). The game's camera for the left eye is E_L · W (W the head camera,
// E_L the eye pose relative to the head reference, metres), so a point in the left eye's view space maps to the right
// eye's through D = E_L · inv(E_R), whatever the world (or a camera-relative origin) is: View_R = View_L · D. The
// projection is 153aed0's off-axis one: only m00 = 2/width, m11 = 2/height and m20/m21 (the projection offsets) depend on
// the eye's field of view; the depth mapping stays.
//
// Every other matrix member is rebuilt from its relation to the view or projection: a member M_L = A_L · F (A the
// view-projection or projection, F whatever the engine multiplies after it: a viewport or 0..1 mapping) becomes
// A_R · inv(A_L) · M_L, and an inverse M_L = G · inv(A_L) becomes M_L · A_L · inv(A_R), so factors the engine adds carry
// over without being named. The frustum vectors at view z = -1 come from the eye's tangents, the camera position moves
// by the eye's offset, and the fp16 copies are packed again. Validate() predicts the left eye's derived members from
// its own view, projection and field of view, which measures every convention this relies on before it is used.
namespace f12020vr::stereoscene {
using Matrix=std::array<float,16>; // row-major

// Byte offsets within SceneView (camera-constants.md).
enum : size_t {
    ViewProjection=0,ViewProjectionNj=64,ViewProjection01=128,ViewProjectionSS=192,ViewProjectionSSNj=256,ProjectionSSNj=320,
    InvViewProjection=384,View=448,InvView=512,Projection=576,ProjectionNj=640,InvProjection=704,InvProjectionNj=768,
    CameraPosition=880,CameraToTopLeftWS=944,TopLeftToTopRightWS=960,TopLeftToBottomLeftWS=976,CameraToCentreWS=992,
    CentreToRightWS=1008,CentreToTopWS=1024,TopLeftPosVS=1040,TopLeftToTopRightVSX=1048,TopLeftToBottomLeftVSY=1052,
    CentrePosVS=1056,CentreToRightVSX=1064,CentreToTopVSY=1068,TopLeftPosVSNj=1088,TopLeftToTopRightVSXNj=1096,
    TopLeftToBottomLeftVSYNj=1100,CentrePosVSNj=1104,CentreToRightVSXNj=1112,CentreToTopVSYNj=1116,InvViewFp16=1120,
    InvProjectionFp16=1152,ViewFp16=1184,
    SceneViewBytes=1216,PreviousOffset=1216,GSceneBytes=4128
};

inline Matrix Load(const uint8_t* base,size_t offset) noexcept { Matrix m{}; std::memcpy(m.data(),base+offset,sizeof(float)*16); return m; }
inline void Store(uint8_t* base,size_t offset,const Matrix& m) noexcept { std::memcpy(base+offset,m.data(),sizeof(float)*16); }
inline void StoreFloats(uint8_t* base,size_t offset,std::initializer_list<float> values) noexcept {
    size_t i=0; for(const float v:values) { std::memcpy(base+offset+i*sizeof(float),&v,sizeof(float)); ++i; }
}
inline float LoadFloat(const uint8_t* base,size_t offset) noexcept { float v{}; std::memcpy(&v,base+offset,sizeof v); return v; }

inline Matrix Multiply(const Matrix& a,const Matrix& b) noexcept {
    Matrix out{};
    for(unsigned r=0;r<4;++r)
        for(unsigned c=0;c<4;++c) {
            double sum=0; for(unsigned k=0;k<4;++k) sum+=double(a[r*4+k])*double(b[k*4+c]);
            out[r*4+c]=float(sum);
        }
    return out;
}
// General 4x4 inverse (cofactors, in double). False for a singular or non-finite matrix.
inline bool Inverse(const Matrix& m,Matrix& out) noexcept {
    double a[16]; for(unsigned i=0;i<16;++i) { a[i]=m[i]; if(!std::isfinite(a[i])) return false; }
    double inv[16];
    inv[0]=a[5]*a[10]*a[15]-a[5]*a[11]*a[14]-a[9]*a[6]*a[15]+a[9]*a[7]*a[14]+a[13]*a[6]*a[11]-a[13]*a[7]*a[10];
    inv[4]=-a[4]*a[10]*a[15]+a[4]*a[11]*a[14]+a[8]*a[6]*a[15]-a[8]*a[7]*a[14]-a[12]*a[6]*a[11]+a[12]*a[7]*a[10];
    inv[8]=a[4]*a[9]*a[15]-a[4]*a[11]*a[13]-a[8]*a[5]*a[15]+a[8]*a[7]*a[13]+a[12]*a[5]*a[11]-a[12]*a[7]*a[9];
    inv[12]=-a[4]*a[9]*a[14]+a[4]*a[10]*a[13]+a[8]*a[5]*a[14]-a[8]*a[6]*a[13]-a[12]*a[5]*a[10]+a[12]*a[6]*a[9];
    inv[1]=-a[1]*a[10]*a[15]+a[1]*a[11]*a[14]+a[9]*a[2]*a[15]-a[9]*a[3]*a[14]-a[13]*a[2]*a[11]+a[13]*a[3]*a[10];
    inv[5]=a[0]*a[10]*a[15]-a[0]*a[11]*a[14]-a[8]*a[2]*a[15]+a[8]*a[3]*a[14]+a[12]*a[2]*a[11]-a[12]*a[3]*a[10];
    inv[9]=-a[0]*a[9]*a[15]+a[0]*a[11]*a[13]+a[8]*a[1]*a[15]-a[8]*a[3]*a[13]-a[12]*a[1]*a[11]+a[12]*a[3]*a[9];
    inv[13]=a[0]*a[9]*a[14]-a[0]*a[10]*a[13]-a[8]*a[1]*a[14]+a[8]*a[2]*a[13]+a[12]*a[1]*a[10]-a[12]*a[2]*a[9];
    inv[2]=a[1]*a[6]*a[15]-a[1]*a[7]*a[14]-a[5]*a[2]*a[15]+a[5]*a[3]*a[14]+a[13]*a[2]*a[7]-a[13]*a[3]*a[6];
    inv[6]=-a[0]*a[6]*a[15]+a[0]*a[7]*a[14]+a[4]*a[2]*a[15]-a[4]*a[3]*a[14]-a[12]*a[2]*a[7]+a[12]*a[3]*a[6];
    inv[10]=a[0]*a[5]*a[15]-a[0]*a[7]*a[13]-a[4]*a[1]*a[15]+a[4]*a[3]*a[13]+a[12]*a[1]*a[7]-a[12]*a[3]*a[5];
    inv[14]=-a[0]*a[5]*a[14]+a[0]*a[6]*a[13]+a[4]*a[1]*a[14]-a[4]*a[2]*a[13]-a[12]*a[1]*a[6]+a[12]*a[2]*a[5];
    inv[3]=-a[1]*a[6]*a[11]+a[1]*a[7]*a[10]+a[5]*a[2]*a[11]-a[5]*a[3]*a[10]-a[9]*a[2]*a[7]+a[9]*a[3]*a[6];
    inv[7]=a[0]*a[6]*a[11]-a[0]*a[7]*a[10]-a[4]*a[2]*a[11]+a[4]*a[3]*a[10]+a[8]*a[2]*a[7]-a[8]*a[3]*a[6];
    inv[11]=-a[0]*a[5]*a[11]+a[0]*a[7]*a[9]+a[4]*a[1]*a[11]-a[4]*a[3]*a[9]-a[8]*a[1]*a[7]+a[8]*a[3]*a[5];
    inv[15]=a[0]*a[5]*a[10]-a[0]*a[6]*a[9]-a[4]*a[1]*a[10]+a[4]*a[2]*a[9]+a[8]*a[1]*a[6]-a[8]*a[2]*a[5];
    const double det=a[0]*inv[0]+a[1]*inv[4]+a[2]*inv[8]+a[3]*inv[12];
    if(!std::isfinite(det) || std::abs(det)<1e-30) return false;
    for(unsigned i=0;i<16;++i) out[i]=float(inv[i]/det);
    return true;
}

// The eye's transform in camera space, as eyecamera::ApplyPose builds it: rows are the eye's axes, then its position.
inline Matrix EyeTransform(const XrPosef& pose) noexcept {
    const auto q=math::Normalize(pose.orientation);
    const XrVector3f x=math::Rotate(q,{1,0,0}),y=math::Rotate(q,{0,1,0}),z=math::Rotate(q,{0,0,1});
    return {x.x,x.y,x.z,0, y.x,y.y,y.z,0, z.x,z.y,z.z,0, pose.position.x,pose.position.y,pose.position.z,1};
}
// D = E_L · inv(E_R): the left eye's view space to the right eye's.
inline bool EyeDelta(const XrPosef& left,const XrPosef& right,Matrix& delta) noexcept {
    Matrix inverseRight{};
    if(!Inverse(EyeTransform(right),inverseRight)) return false;
    delta=Multiply(EyeTransform(left),inverseRight);
    return true;
}

struct Tangents { float l,r,d,u; };
inline Tangents FromFov(XrFovf fov) noexcept { return {std::tan(fov.angleLeft),std::tan(fov.angleRight),std::tan(fov.angleDown),std::tan(fov.angleUp)}; }
// 153aed0's fov terms for the eye's tangents (eyecamera::ApplyFov's width, height and offsets).
inline void SetFovTerms(Matrix& p,const Tangents& t) noexcept {
    p[0]=2.f/(t.r-t.l); p[5]=2.f/(t.u-t.d); p[8]=(t.r+t.l)/(t.r-t.l); p[9]=(t.u+t.d)/(t.u-t.d);
}
inline float RelativeError(float a,float b) noexcept { return std::abs(a-b)/std::max(1e-6f,std::max(std::abs(a),std::abs(b))); }

// Half precision (round to nearest even), for the fp16 copies.
inline uint16_t Half(float value) noexcept {
    uint32_t bits; std::memcpy(&bits,&value,sizeof bits);
    const uint32_t sign=(bits>>16)&0x8000u;
    int exponent=int((bits>>23)&0xff)-127+15;
    uint32_t mantissa=bits&0x7fffffu;
    if(((bits>>23)&0xff)==0xff) return uint16_t(sign|0x7c00u|(mantissa ? 0x200u : 0u));
    if(exponent>=31) return uint16_t(sign|0x7c00u);
    if(exponent<=0) {
        if(exponent<-10) return uint16_t(sign);
        mantissa|=0x800000u;
        const unsigned shift=unsigned(14-exponent);
        uint32_t half=mantissa>>shift;
        const uint32_t rest=mantissa&((1u<<shift)-1),halfway=1u<<(shift-1);
        if(rest>halfway || (rest==halfway && (half&1u))) ++half;
        return uint16_t(sign|half);
    }
    uint32_t half=(uint32_t(exponent)<<10)|(mantissa>>13);
    const uint32_t rest=mantissa&0x1fffu;
    if(rest>0x1000u || (rest==0x1000u && (half&1u))) ++half;
    return uint16_t(sign|half);
}
// fmat44_fp16: four rows of uint2, each row's four values as halves, low half first.
inline void StoreFp16(uint8_t* base,size_t offset,const Matrix& m) noexcept {
    for(unsigned r=0;r<4;++r)
        for(unsigned c=0;c<4;c+=2) {
            const uint32_t packed=uint32_t(Half(m[r*4+c]))|(uint32_t(Half(m[r*4+c+1]))<<16);
            std::memcpy(base+offset+r*8+c*2,&packed,sizeof packed);
        }
}

// The frustum members at view z = -1 for the eye's tangents, world-space ones through invView's rotation.
inline void StoreFrustum(uint8_t* base,const Tangents& t,const Matrix& invView) noexcept {
    const auto world=[&](float x,float y,float z) {
        return std::array<float,3>{x*invView[0]+y*invView[4]+z*invView[8],x*invView[1]+y*invView[5]+z*invView[9],x*invView[2]+y*invView[6]+z*invView[10]};
    };
    const float cx=(t.l+t.r)/2,cy=(t.u+t.d)/2,hx=(t.r-t.l)/2,hy=(t.u-t.d)/2;
    const auto put3=[&](size_t offset,const std::array<float,3>& v) { StoreFloats(base,offset,{v[0],v[1],v[2]}); };
    put3(CameraToTopLeftWS,world(t.l,t.u,-1)); put3(TopLeftToTopRightWS,world(t.r-t.l,0,0)); put3(TopLeftToBottomLeftWS,world(0,t.d-t.u,0));
    put3(CameraToCentreWS,world(cx,cy,-1)); put3(CentreToRightWS,world(hx,0,0)); put3(CentreToTopWS,world(0,hy,0));
    for(const size_t at:{size_t(TopLeftPosVS),size_t(TopLeftPosVSNj)}) StoreFloats(base,at,{t.l,t.u,t.r-t.l,t.d-t.u});
    for(const size_t at:{size_t(CentrePosVS),size_t(CentrePosVSNj)}) StoreFloats(base,at,{cx,cy,hx,hy});
}

// How well the left eye's own members follow the relations Build relies on (largest relative error per group; a
// value under ~1e-3 means the relation holds). Diagnostics for the lab, before the right eye is ever shown.
struct Check {
    float projectionFov{},viewProjection{},inverses{},frustumVS{},frustumWS{},fp16{};
    unsigned fp16Mismatches{};
};
inline float MatrixError(const Matrix& a,const Matrix& b) noexcept {
    float worst{}; float scale{};
    for(unsigned i=0;i<16;++i) scale=std::max(scale,std::max(std::abs(a[i]),std::abs(b[i])));
    for(unsigned i=0;i<16;++i) worst=std::max(worst,std::abs(a[i]-b[i])/std::max(1e-6f,scale));
    return worst;
}
inline Check Validate(const uint8_t* left,XrFovf fov) noexcept {
    Check check;
    const auto t=FromFov(fov);
    const Matrix view=Load(left,View),projection=Load(left,Projection);
    Matrix expected=projection; SetFovTerms(expected,t);
    check.projectionFov=MatrixError(projection,expected);
    check.viewProjection=std::max(MatrixError(Load(left,ViewProjection),Multiply(view,projection)),MatrixError(Load(left,ViewProjectionNj),Multiply(view,projection)));
    Matrix inverseView{},inverseProjection{},inverseViewProjection{};
    if(Inverse(view,inverseView) && Inverse(projection,inverseProjection) && Inverse(Multiply(view,projection),inverseViewProjection))
        check.inverses=std::max({MatrixError(Load(left,InvView),inverseView),MatrixError(Load(left,InvProjection),inverseProjection),
                                 MatrixError(Load(left,InvViewProjection),inverseViewProjection)});
    else check.inverses=1;
    uint8_t predicted[SceneViewBytes]{};
    std::memcpy(predicted,left,SceneViewBytes);
    StoreFrustum(predicted,t,Load(left,InvView));
    for(size_t at=TopLeftPosVS;at<InvViewFp16;at+=4)
        if(at<1072 || at>=TopLeftPosVSNj) check.frustumVS=std::max(check.frustumVS,RelativeError(LoadFloat(left,at),LoadFloat(predicted,at)));
    for(size_t at=CameraToTopLeftWS;at<TopLeftPosVS;at+=16)
        for(size_t c=0;c<3;++c) check.frustumWS=std::max(check.frustumWS,std::abs(LoadFloat(left,at+c*4)-LoadFloat(predicted,at+c*4)));
    StoreFp16(predicted,InvViewFp16,Load(left,InvView)); StoreFp16(predicted,InvProjectionFp16,Load(left,InvProjection)); StoreFp16(predicted,ViewFp16,view);
    for(size_t at=InvViewFp16;at<SceneViewBytes;at+=2) {
        uint16_t a{},b{}; std::memcpy(&a,left+at,2); std::memcpy(&b,predicted+at,2);
        if(a!=b) ++check.fp16Mismatches;
    }
    return check;
}

// The right eye's SceneView from the left's (both SceneViewBytes). False leaves right untouched: the left eye's
// projection does not carry the left field of view, or a matrix cannot be inverted.
inline bool Build(const uint8_t* left,const XrPosef& leftPose,const XrPosef& rightPose,XrFovf leftFov,XrFovf rightFov,uint8_t* right) noexcept {
    const auto tl=FromFov(leftFov),tr=FromFov(rightFov);
    const Matrix viewL=Load(left,View),projectionL=Load(left,Projection);
    Matrix check=projectionL; SetFovTerms(check,tl);
    if(MatrixError(projectionL,check)>1e-3f) return false;
    Matrix delta{};
    if(!EyeDelta(leftPose,rightPose,delta)) return false;
    const Matrix viewR=Multiply(viewL,delta);
    Matrix projectionR=projectionL; SetFovTerms(projectionR,tr);
    const Matrix vpL=Multiply(viewL,projectionL),vpR=Multiply(viewR,projectionR);
    Matrix inverseViewL{},inverseViewR{},inverseProjectionR{},inverseVpL{},inverseVpR{},inverseProjectionL{};
    if(!Inverse(viewL,inverseViewL) || !Inverse(viewR,inverseViewR) || !Inverse(projectionR,inverseProjectionR) || !Inverse(projectionL,inverseProjectionL) ||
       !Inverse(vpL,inverseVpL) || !Inverse(vpR,inverseVpR)) return false;
    uint8_t out[SceneViewBytes];
    std::memcpy(out,left,SceneViewBytes);
    // M = A · F  ->  A_R · inv(A_L) · M_L
    const Matrix vpChange=Multiply(vpR,inverseVpL),projectionChange=Multiply(projectionR,inverseProjectionL);
    for(const size_t at:{size_t(ViewProjection),size_t(ViewProjectionNj),size_t(ViewProjection01),size_t(ViewProjectionSS),size_t(ViewProjectionSSNj)})
        Store(out,at,Multiply(vpChange,Load(left,at)));
    for(const size_t at:{size_t(ProjectionSSNj),size_t(Projection),size_t(ProjectionNj)}) Store(out,at,Multiply(projectionChange,Load(left,at)));
    // M = G · inv(A)  ->  M_L · A_L · inv(A_R)
    Store(out,InvViewProjection,Multiply(Multiply(Load(left,InvViewProjection),vpL),inverseVpR));
    for(const size_t at:{size_t(InvProjection),size_t(InvProjectionNj)}) Store(out,at,Multiply(Multiply(Load(left,at),projectionL),inverseProjectionR));
    Store(out,View,viewR);
    Store(out,InvView,Multiply(Multiply(Load(left,InvView),viewL),inverseViewR));
    // The camera moves by the eye's offset in the world (translation rows of the inverse views).
    StoreFloats(out,CameraPosition,{LoadFloat(left,CameraPosition)+inverseViewR[12]-inverseViewL[12],LoadFloat(left,CameraPosition+4)+inverseViewR[13]-inverseViewL[13],
                                     LoadFloat(left,CameraPosition+8)+inverseViewR[14]-inverseViewL[14]});
    StoreFrustum(out,tr,Load(out,InvView));
    StoreFp16(out,InvViewFp16,Load(out,InvView)); StoreFp16(out,InvProjectionFp16,Load(out,InvProjection)); StoreFp16(out,ViewFp16,viewR);
    for(size_t i=0;i<SceneViewBytes;i+=4) if(!std::isfinite(LoadFloat(out,i)) && std::isfinite(LoadFloat(left,i)) && (i<InvViewFp16)) return false;
    std::memcpy(right,out,SceneViewBytes);
    return true;
}
}
