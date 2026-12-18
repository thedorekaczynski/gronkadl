# Aimed abilities

Heroes lists dedicated controls for Sleep Dagger, Healing Needles,
Guided Owl, Killing Blow, Assassinate and defensive abilities, a page per
hero that has one, with the hero you play pinned first. A hero with
nothing to set has no page. Opening Heroes, or changing heroes, selects
the hero you play. Healing Needles' card reports the current magazine
while Nurse Harrow is alive and in her normal form. Combat / Dodge holds
every defensive ability's attack picks. Generic presets stay inactive,
including their saved binds.

Choose a mode on Sleep Dagger's card. An ordinary throw needs no modifier.
The first press decides who controls the cast.

| On the first press | What happens |
|---|---|
| Aiming at the jungle, ground or an objective | Your input passes straight through, even if a hero is nearby. |
| A recognized farm unit is directly in front of the hero | The unit takes priority. The throw stays manual. |
| Crosshair intersects an eligible enemy hero's collision box | The assist checks the shot. A blocked route, immunity or missing intercept cancels the attempt. |
| No hero passes the visibility check | The throw stays manual. |
| Tab or Alt is already held | The game handles the press. Tab can be used for upgrades. |

A press waits at most 1.2 seconds for alignment. With Steer camera or
Wait for crosshair, pulling the crosshair 6 degrees further from the
target than it got drops the wait. Those timings are fixed: the card has
no sliders for them.

The tracking cone limits which heroes qualify. A hero merely inside the
cone cannot take a manual throw. Holding a manual key while a hero moves
under the crosshair keeps the throw manual. Detection uses the current
snapshot and boxes, so a unit absent from that snapshot cannot take
priority over a hero behind it.

A hero bind only listens while playing its
owner. Changing heroes releases a held switch and requires a fresh press.
Saving a profile while holding a key records the switch's underlying
setting. A Toggle binding changes that setting on each press.

| Mode | How it aims |
|---|---|
| pSilent | Changes the command angles during the cast. The camera stays under player control. |
| Steer camera | Turns the view onto the target at a fixed rate. The cast starts when aligned. |
| Wait for crosshair | Waits for manual alignment. The player controls the view. |

During an assisted request, ordinary gun aim and trigger defer to the
ability. A command-only turn rotates the player's existing movement into
the new axes. A movement ability that supplies its own movement keeps it.
The chosen target stays fixed. Losing the victim cancels a pending cast.
After release the assist can stop updating aim, but cannot undo the cast.
The camera stops steering on the command that ends the request.

| Feedback | What happened |
|---|---|
| Cast cancelled | A held request was released or the crosshair moved away. |
| Cast expired | A queued press reached its wait limit. |
| Cast not accepted | No start, cooldown change or completion was observed within 0.3 seconds. |
| Cast timed out | Tracking stopped because completion was still missing after the expected windup and its grace period. |
| Target immune | The selected hero cannot take spirit damage. |
| No intercept | The predictor could not find a meeting point. |
| Uncertain hit | Check escape paths rejected the shot when the key was released. |

Feedback describes what the client observed. It cannot confirm whether
a released projectile landed. A fresh press starts a new request.

## Sleep Dagger

[The ability data](abilities/haze.md) lists 0.2 seconds of base windup,
3500 units per second, gravity scale 0.2, a 24.5-unit hit radius and
1.5 units against the world. Lead includes remaining windup and flight.
Every active command recomputes the intercept using the latest motion.
The marker includes drop and launch bias. With horizontal steering only,
it keeps the camera's pitch. A stop or turn after release can still make
the shot miss.

Visible only checks the route to the predicted impact. It approximates
the arc with up to six straight centerline traces and checks moving
trooper boxes expanded by the projectile radius. This can miss a graze
on world geometry or reject a near miss at a box corner. A failed trace
or missing intercept cancels an assisted request. A brief reason appears
near the crosshair. A new press starts over.

The Sleep Dagger gear keeps targeting and display separate.

- **Check escape paths** requires every tested path to intersect the
  shot. It can reject a clear shot if the target could stop, jump or turn
  away. Leave it off for ordinary prediction. A pending press waits for
  a safer shot within its 1.2 seconds, then expires.
- **Show aim point** draws a ring during a cast. Hiding the ring leaves
  the cast decision alone. Sleep Dagger has no ready mark.
