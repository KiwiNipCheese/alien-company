#pragma once
#include <cstdint>
#include <string>

// The partner's device shows what they see ([spawn] remote_device_screens; net/device_screen_wire.h, DSC1).
// RVAs into retail AI.exe dde66521...
//
// Every screen a player works on is one Flash movie of the game, found by its name in the UI registry ([134A78C]+38, +3C), drawn into one texture that every such device shows:
// hacking device, reaction game and terminal into screen_anim_int_13, the wall unit into 12, a keypad into 1 and 2, the Rewire box into 04 (one movie, 1920 wide, over both its glasses). This machine has the same movies. So the partner's game reads
// what its movie shows, element by element, and this one puts its own movie into the same state and lets the game draw it.
//   +0C active (it runs and is drawn), +28 loaded, +29 on its way out, +08 the movie, +68 its root; 40FE60 / 41F8F0(name) ask for it and give it back (counted, +AC).
//   A movie takes input only after its class has signed on for buttons (423E80, called when the own player's device opens it): never done here. No round, code, page list or timer is
//   started in the mirrored movie: its clips are set to frames, its fields to texts. It cannot win, fail, unlock or read anything. What its class does every frame besides running
//   the movie (44B330 the sticks, 44D630, 44C960) is left out for it.
//   The own player's screen always wins: the moment the game notes a device (3764F0) or asks for the movie (40FE60) for them, the movie gets back what it had, and the mirror waits.
//   A terminal's glass changes from the waiting page to the movie by its own display's pins (terminal_entered, terminal_idle); so does the partner's here.
//   The Rewire box: rooms, systems, cursor, power in use and power left. Its glass is dark until the movie is loaded, no pin has to do with it. Its own class signs on for the keys
//   (436000) when the box in the level has opened, not when the movie loads (421F60, 40BFA0). Two things are its own: the movie calls the game from its frames and every frame
//   (sounds, a light, "shut": event 4 to the box this machine's player used last), so all its calls are cut off while it is here for the mirror (43A0A0, the one way of every movie
//   into the game); and a movie is good for one use a load, so this machine's own player takes over the one that is there, fresh, with its load (net/device_screen_wire.h OnceMovie).
//   The game itself asks for one of these movies by name outside its own device: every step of a player's action service (2807D0, 28083E) lets that player's aim go (71AE0) as long
//   as "terminal_interaction" runs, and the aim is what holds the motion tracker and a weapon up. Whose terminal it is it does not ask: there was one player. With the partner's
//   terminal mirrored this player's tracker went down again whenever it was raised. DeviceScreensPartnersTerminal answers for the movie there
//   (full_player_held.cpp PrivateUi; tools\snapshot\own_tracker_check.py).
//   The level's map on the box's right glass is a second movie, loaded into the first by the box's script and filled by calls out of what its player's own map knows. The partner's
//   game tells those calls as they are made (hook AE6BA0, the one way of the game into any movie; MapOps), and they are made here into the mirrored movie. Given back, the map is
//   taken out of it again (MapClear): the next to use it gets it as it came from the file. [spawn] remote_rewire_map.
//   A keypad: display and keys, two movies its script loads when somebody is near and goes on driving ("enter code", "access granted"). What this machine's own script asks of them
//   while they show the partner's is kept and done after (HeldCalls); what they would say to the game (a code that is right or wrong, sounds) is cut off. The code itself is never
//   told. The use goes on for 2.5 s after the hands are gone: the display still says right or wrong. [spawn] remote_keypad_screen.
namespace aimp {
void DeviceScreensInstall(uintptr_t base);
void DeviceScreensOutput(uintptr_t base, uintptr_t entity, uint32_t key);     // every script output, CATHODE section held (player_hiding_native.cpp PrivateOutput)
void DeviceScreensReset();
void DeviceScreensTick(uint64_t authority, const uint64_t* admitted, unsigned count, bool gameplay);
bool DeviceScreensReceive(uint64_t sender, const uint8_t* data, unsigned size);
void DeviceScreensPhase(uintptr_t base, void* manager, unsigned mode);        // door_trace.cpp ProcessTriggers
bool DeviceScreensPartnersTerminal();                                          // the terminal movie runs for the partner alone: this player reads nothing. Any thread.
std::string DeviceScreensJson();
}
