# Aimed abilities

Heroes lists dedicated controls for Sleep Dagger, Healing Needles,
Guided Owl, Killing Blow, Assassinate and defensive abilities, a page per
hero, with the hero you play pinned first. Healing Needles' card reports the
current magazine while Nurse Harrow is alive and in her normal form. Combat
/ Dodge holds every defensive ability's attack picks. Generic
presets stay inactive, including their saved binds. The complete hero
roster remains available for portraits and ability icons.

Choose a mode on Sleep Dagger's card. Hold Alt for manual input. Tab leaves
upgrades to the game. A press with no hero candidate passes through so
objectives can be targeted. A hero bind only listens while playing its
owner. Changing heroes releases a held switch and requires a fresh press.
Saving a profile while holding a key records the switch's underlying
setting. A Toggle binding changes that setting on each press.

| Mode | How it aims |
|---|---|
| pSilent | Changes the command angles during the cast. The camera stays under player control. |
| Steer camera | Turns the view using the response and speed controls. The cast starts when aligned. |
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
| Uncertain hit | Sure hits only rejected the shot when the key was released. |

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

Sure hits only checks simulated movement alternatives before release.
It can reject a clear shot if the target could stop, jump or turn away.
Leave it off for ordinary prediction. A held request can wait for a safer
shot. Release an uncertain request to cancel.
