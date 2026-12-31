#pragma once
#include <cmath>
// Where a thing that hangs on a bone is in the world: the bone (model space: place t, turn q) through the matrix the body is drawn with
// (body+400, row vectors), as the 3x4 that 4BC500 takes (rows of the world, columns of the thing's own axes). Pure; tools/test_visor_place.cpp.
namespace aimp::visor_place {
inline void Turn(const float q[4],const float v[3],float out[3]){      // x y z w
    const float x=2*(q[1]*v[2]-q[2]*v[1]),y=2*(q[2]*v[0]-q[0]*v[2]),z=2*(q[0]*v[1]-q[1]*v[0]);
    out[0]=v[0]+q[3]*x+q[1]*z-q[2]*y;out[1]=v[1]+q[3]*y+q[2]*x-q[0]*z;out[2]=v[2]+q[3]*z+q[0]*y-q[1]*x;
}
// The visor composite stands upright (y up, its front -z); the chest bone has its x up and its z to the front. Its own mesh is stored in the
// bone's axes and turned upright inside the composite, so this is that turn taken back: (x, y, z) -> (y, x, -z), half a turn about (1, 1, 0).
inline void OnChest(const float bone[4],float out[4]){
    const float h=std::sqrt(0.5f),x=bone[0],y=bone[1],z=bone[2],w=bone[3];
    out[0]=h*(w-z);out[1]=h*(w+z);out[2]=h*(x-y);out[3]=-h*(x+y);
}
// How far the middle of the glass is from the head joint, both in the body's own space: about 0.10 m on a helmet that is closed. One test game had it
// beside the shoulder and passed, because only "placed" was asked for.
inline float FromHead(const float t[3],const float upright[4],const float head[3]){
    const float middle[3]={0.f,0.329f,-0.090f};float a[3];Turn(upright,middle,a);float sum=0;for(unsigned j=0;j<3;++j){const float d=t[j]+a[j]-head[j];sum+=d*d;}return std::sqrt(sum);
}
inline bool At(const float t[3],const float q[4],const float body[16],const float glide[3],float out[12]){
    for(unsigned k=0;k<3;++k){const float axis[3]={k==0?1.f:0.f,k==1?1.f:0.f,k==2?1.f:0.f};float a[3];Turn(q,axis,a);
        for(unsigned j=0;j<3;++j)out[4*j+k]=a[0]*body[j]+a[1]*body[4+j]+a[2]*body[8+j];}
    for(unsigned j=0;j<3;++j)out[4*j+3]=t[0]*body[j]+t[1]*body[4+j]+t[2]*body[8+j]+body[12+j]+glide[j];
    for(unsigned i=0;i<12;++i)if(!std::isfinite(out[i])||std::fabs(out[i])>100000.f)return false;
    for(unsigned k=0;k<3;++k){const float n=out[k]*out[k]+out[4+k]*out[4+k]+out[8+k]*out[8+k];if(n<0.9f||n>1.1f)return false;}
    return true;
}
}
