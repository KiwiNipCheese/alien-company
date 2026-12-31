#pragma once
#include <cstdint>

// A scene that holds this machine's player long after its own end, with nothing else driving the body. The decisions, without the engine.
//
// A CAGEAnimation lays its player on the last pose of its track and leaves it there: the level's next step (a get-up, a command, the scene's own
// animation_finished) lets it go. When that step is lost, nothing ever does (SCI_HOSPITALLOWER [M10]_EndSceneAlienCA: the host lay
// on the floor for the rest of the level). The catalog may not lose it any more (tools/trigger-manifest/bodies.py); this is the way out for what is
// lost some other way, like the fall of mission 2 on a bad link (CAGEAnimation_tunnel_fall).
//
// Not a hold: a scene that waits for a press (scene_catalog.h player 2), one whose time a device holds (timed false), and whatever a command of the
// level does with the body after the scene (body+3570/+3574: a loop that plays until the next step is the story's own).
namespace aimp::scene_hold {
constexpr uint32_t kOrphanMs = 10000, kAgainMs = 1500;      // of the game's own frames, so neither a pause nor a film counts
enum class Do : uint8_t { None, EndScene, EndAction, GiveUp };
struct Watch {
    bool live = false, seen = false; uint32_t heldMs = 0, triedMs = 0; unsigned tries = 0;
    void Begin(bool holds) { *this = {}; live = holds; }
    // authored: a scripted animation has the body. commanded: a command of the level has it, not the scene.
    // over: the scene has been longer than its own length. running: it has not said yet that it ended. ms: since the last look.
    Do See(bool authored, bool commanded, bool over, bool running, uint32_t ms) {
        if (!live) return Do::None;
        if (!authored) { if (seen) live = false; return Do::None; }        // let go: what holds the body later is another thing's business
        seen = true;
        if (commanded || !over) { heldMs = triedMs = 0; tries = 0; return Do::None; }
        heldMs += ms;
        if (tries) { triedMs += ms; if (triedMs < kAgainMs) return Do::None; }
        else if (heldMs < kOrphanMs) return Do::None;
        triedMs = 0;
        if (!tries++ && running) return Do::EndScene;                       // its own end first: camera, weapon and the story behind it
        if (tries <= 3) return Do::EndAction;
        live = false; return Do::GiveUp;
    }
};
}  // namespace aimp::scene_hold
