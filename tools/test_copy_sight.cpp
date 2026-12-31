// Where the host's NPCs look for the friend, and when its copy ducks under a table (copy_sight.h, copy_duck.h), against the numbers
// both games gave at the same moment (twin sight_points_client).
#include "game/copy_sight.h"
#include "game/copy_duck.h"
#include "game/sight_points.h"
#include <cassert>
#include <cstdio>
namespace {
using namespace aimp;
bool Near(const float* a,float x,float y,float z,float by=0.006f){return std::fabs(a[0]-x)<by&&std::fabs(a[1]-y)<by&&std::fabs(a[2]-z)<by;}
copy_sight::Owner At(float right,float up,float ahead,float pitch,bool leans){      // yaw 0: x right, z ahead
    copy_sight::Owner o;o.valid=true;o.eye[0]=right;o.eye[1]=up;o.eye[2]=ahead;o.look[1]=std::sin(pitch);o.look[2]=std::cos(pitch);o.leans=leans;return o;}
full_player_input::Frame Frame(float eye,uint8_t peek){full_player_input::Frame f;f.aim.valid=1;f.aim.cameraOffset[1]=eye;f.peek=peek;return f;}
}
int main(){
    const float feet[3]={0,0,0};float a[3];
    // The owner's own anchor (its head bone, or its camera while it leans), from its eye.
    assert(copy_sight::Anchor(At(0,1.573f,-0.137f,0,false),feet,a)&&Near(a,0,1.616f,0.038f));      // standing
    assert(copy_sight::Anchor(At(0,0.840f,-0.137f,0,false),feet,a)&&Near(a,0,0.884f,0.038f));      // crouched, and in a vent
    assert(copy_sight::Anchor(At(0,0.290f,-0.095f,0,false),feet,a)&&Near(a,0,0.332f,0.080f));      // under a table
    assert(copy_sight::Anchor(At(0,1.508f,-0.087f,1.34f,false),feet,a)&&Near(a,0,1.688f,-0.089f,0.01f)); // looking up
    assert(copy_sight::Anchor(At(-0.634f,1.572f,-0.137f,0,true),feet,a)&&Near(a,-0.634f,1.572f,-0.137f)); // out to the left
    // At the copy's own place, turned with its owner.
    {auto o=At(0,1.573f,0,0,false);o.eye[0]=-0.137f;o.look[0]=1;o.look[2]=0;const float there[3]={10,5,20};o.root[0]=10.4f;o.root[1]=5;o.root[2]=20;
     assert(copy_sight::Anchor(o,there,a)&&Near(a,10.038f,6.616f,20));}
    // Not used: nothing known, too old, somewhere else, held by something, no eye of a standing body, no look.
    auto o=At(0,1.573f,-0.137f,0,false);o.valid=false;assert(!copy_sight::Anchor(o,feet,a));
    o=At(0,1.573f,-0.137f,0,false);o.ageMs=copy_sight::kFreshMs+1;assert(!copy_sight::Anchor(o,feet,a));
    o=At(0,1.573f,-0.137f,0,false);o.root[0]=copy_sight::kApartM+.01f;assert(!copy_sight::Anchor(o,feet,a));
    o=At(0,1.573f,-0.137f,0,false);o.held=true;assert(!copy_sight::Anchor(o,feet,a));
    assert(!copy_sight::Anchor(At(0,1.573f,-1.4f,0,false),feet,a)&&!copy_sight::Anchor(At(0,-0.5f,0,0,false),feet,a));
    o=At(0,1.573f,-0.137f,0,false);o.look[1]=NAN;assert(!copy_sight::Anchor(o,feet,a));
    o=At(0,NAN,-0.137f,0,false);assert(!copy_sight::Anchor(o,feet,a));
    // Under a table: only a crouched owner whose eye is below a crouched one's.
    using F=full_player_input::Frame;copy_duck::Duck d;const uint8_t low=F::kCrouched;
    assert(!d.Step(Frame(1.573f,0),true,false,true)&&!d.Step(Frame(0.843f,low),true,false,true)&&!d.Step(Frame(0.808f,low),true,false,true)); // stands, crouch-walks, crouched and looking up
    assert(!d.Step(Frame(0.80f,low),true,false,true)&&d.Step(Frame(0.60f,low),true,false,true)&&std::fabs(d.drop-0.24f)<1e-4f);
    assert(d.Step(Frame(0.29f,low),true,false,true)&&std::fabs(d.drop-0.55f)<1e-4f);
    assert(d.Step(Frame(0.20f,low),true,false,true)&&std::fabs(d.drop-0.55f)<1e-4f);                                 // never more than all the way
    assert(d.Step(Frame(1.0f,uint8_t(low|F::kLeans)),true,false,true)&&std::fabs(d.drop-0.55f)<1e-4f);             // looks out from under it: stays down
    assert(d.Step(Frame(0.78f,low),true,false,true)&&!d.Step(Frame(0.81f,low),true,false,true)&&d.drop==0);
    assert(!d.Step(Frame(0.29f,uint8_t(low|F::kInVent)),true,false,true));                                             // a vent is no table
    assert(!d.Step(Frame(0.29f,low),false,false,true)&&!d.Step(Frame(0.29f,low),true,true,true)&&!d.Step(Frame(0.29f,low),true,false,false)); // stale, held, the copy stands
    // A hitch: it stays down until its owner is heard of again, unless something else takes it.
    assert(d.Step(Frame(0.29f,low),true,false,true)&&d.Step(Frame(1.573f,0),false,false,true)&&std::fabs(d.drop-0.55f)<1e-4f&&!d.Step(Frame(1.573f,0),true,false,true));
    assert(d.Step(Frame(0.29f,low),true,false,true)&&!d.Step(Frame(0.29f,low),false,true,true)&&d.drop==0);
    {auto f=Frame(0.29f,low);f.traversal.kind=full_player_input::TraversalCue::World;assert(!d.Step(f,true,false,true));}
    std::puts("copy sight and duck: ok");return 0;
}
