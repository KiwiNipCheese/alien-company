#pragma once
// The partner was dragged out of its cupboard, and what its game had said from inside comes after that. Pure (tools/test_hiding_drag.cpp).
//
// The states of a hiding player are taken one by one, each once the one before it is shown. One that waits when a drag-out begins waits until that is over, and
// "he is out" behind it. The end of the drag-out let go of the body and forgot the state that waited: the next frame carried it out, the body was held in the cupboard
// again, invisible and without a floor, and "he is out" had to wait for an animation that a downed player's body no longer plays (spectate_locker_host: held for 3 s, 91 m below its owner; 0.10.28 to 0.10.30).
// Only after one that was played to its end: a drag-out that is broken off (its beginning came too late on the hiding player's own PC, the Alien is gone) can leave its victim
// inside, and what that one says from there holds.
// So after a drag-out nothing from inside is shown any more, until the partner has been outside once: that alone says that it can be in a cupboard again.
namespace aimp::hiding_drag {
class After {
public:
    // The drag-out is over here. outsideShown: "he is out" has come and been shown already, while it played.
    void Ended(bool outsideShown) { over_ = !outsideShown; }
    // A state is due. True: it is passed over, as if it had been shown, and the next one may come.
    bool Passes(bool outside) const { return over_ && !outside; }
    void Shown(bool outside) { if (outside) over_ = false; }
    void Forget() { over_ = false; }
    bool Waits() const { return over_; }
private:
    bool over_ = false;
};
}