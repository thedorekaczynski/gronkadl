# Chams

Visuals / Players / Chams has two styles. Model is the default style.
The Chams switch starts off. Color settings are saved independently.

## Model

The renderer copies the submitted mesh batch and identifies living
heroes by the entity index in each mesh's owner field, the part the
engine itself reads, and confirms the hero's current pawn handle is still
live. It skips the local player, dormant heroes and unknown owners. The
original material pointers stay intact. While the Behind walls colour is
still compiling, the visible colour is drawn alone.

The log records each model colour made or refused, and a line each time
what the draws see changes: heroes published, whether any batch matched
one, whether a colour wasn't ready, and whether anything was drawn.

With Behind walls enabled, an enemy is drawn first using a solid tint
(red by default). That pass ignores depth and writes neither depth nor
stencil. The ordinary depth-tested pass then draws the visible parts with
an unlit material. The result can show a visible arm and a covered torso
in different colors. Teammates use only the front pass, if enabled.
Behind walls refers to obstruction by geometry. It does not reveal a
missing or culled model.

The menu preview uses a sample mesh and a simulated occluder. It shows
the color split. Only a scene with actual geometry can confirm the
engine's draw order, coverage and edges. When the scene layout cannot
be verified or the mesh batch cannot be copied, the game keeps its own
draw. The model palette holds up to 96 distinct material variants.

## Outline fill

This style uses the game's reveal effect. It supports Opacity and Fill
to health. A single fill color applies across the silhouette. With
Behind walls on, an enemy whose line of sight is hidden (every point
traced blocked, as ESP reads it) takes the Behind walls colour as a
whole; one in sight, or not traced yet, keeps the visible colour. The
following sections describe this style.

## The game's outline pass

Every frame each player pawn's outline update (`client.dll`) calls one
function to decide how the pawn is outlined:

```
uint32_t decide(pawn, uint32_t* rgba, float* width, float* fill)
```

The update sets the defaults first (width 4, fill -1), and hands the
answer to the outline manager (`CCitadelOutlineManager`), which keeps one
entry per pawn (the pawn, the mode, the colour, the width and the fill) and
draws them with the game's outline shaders (`outline_buffer`,
`generate_outlines`). A mode of 0 removes the pawn's entry.

What the function decides, from its code:

| mode | when the game answers it | drawn |
|---|---|---|
| 3 | the local player | nothing |
| 2 | an enemy revealed after it hurt you (colour, width and fill from the generic data) | the pawn filled with the colour, through walls and in sight |
| 1 | an enemy in sight while `citadel_player_outline_enemies` is on | an edge |
| 0 | otherwise | nothing |

The colour is four bytes, red the lowest (`0xAABBGGRR`). Its alpha byte
does not make the fill see-through: a quarter alpha draws the same as a
full one. The fill argument is how far up the pawn the fill reaches, 0 to
1; below 0 the outline manager fills to the pawn's health over its
maximum, which is how the game's own reveal shows health.

## The fill's strength

The fill is drawn with `materials/dev/glow_health_color.vmat`, on the
`outline_buffer` shader. The shader takes four constants:
`g_flBottomAlpha` and `g_flBottomScreenBrightness` for the part below the
fill line, `g_flTopAlpha` and `g_flTopScreenBrightness` above it. The
material sets constants under older names the shader no longer has, so
the shader's defaults apply: 0.2 alpha below the line, none above, the
scene at 0.5 behind both. That is a faint tint, not a solid colour.

Seen in a match, the shader adds the colour times the alpha to the scene
times the brightness. So alpha 1 with brightness 0 is one flat colour,
and alpha a with brightness 1 - a is a true opacity of a.

Chams makes its own copy of that material from text, on the same shader,
with the part below the line at the chosen opacity and the scene at one
minus it (the part above the line stays the game's). It puts the copy in
the fill's slot while chams is on, and puts the game's back when chams is
turned off and on unload:

- the material is made by the engine itself (`game/material`): tier0's
  `LoadKV3` (exported by name) reads the text into a KeyValues3 that owns
  its storage, and the material system's create method
  (`VMaterialSystem2_001`) compiles it. The method is found by shape: the
  first slot of the interface that opens by allocating the material and
  tags its name as a material resource. The lookup by name tags without
  allocating, and the copy tests the material it is given first.
- the slot is found by the material's name in the client's precache
  table, whose code stores each name, then the address of the slot its
  handle is loaded into.

A made material is never released, and the text and name it was made from
stay on the process heap, since the game may still draw with it after the
DLL is gone. The copy fills every pawn the outline pass fills while chams
is on, so the game's own reveal is drawn at the same strength.

## How chams answers

The worker publishes the heroes it read each tick (pawn, enemy or not,
alive, networked). On the game's main thread the decision is run as the
game wrote it, then, for a living, networked enemy (and a teammate when
Teammates is on), its answer is replaced by mode 2 with the user's colour,
filled all the way up, or to its health with Fill to health. Every other
pawn, a dead or dormant hero, and every pawn while chams is off keeps the
game's own answer, so turning chams off gives the game's outlines back on
the next frame.

## Finding it

`game/outline` finds the decision by name and shape on each load:

1. the string `citadel_player_outline_enemies`, and the code that
   registers it (`lea rdx, name; lea rcx, variable`);
2. the one function that loads the variable's value (`mov r, [variable+8]`);
3. that function has one caller, and the caller sets the width (4.0) and
   the fill (-1.0) just before the call.

Any step that finds none, or more than one, leaves chams off and says why
(Developer, probes, Game / Outlines). When the fill's material or its slot
isn't found, chams still fills with the game's own faint material and
says why (Developer, probes, Chams / Fill). `gk_tests` finds the decision
and the fill's slot in the installed client, refuses copies without their
names, and finds the material system's create slot in the installed
materialsystem2.dll.

## Not covered

- Whether the server sends a pawn's position while the client can't see
  it is the game's choice: a dormant hero has no current position, so
  chams leaves it to the game (nothing drawn).
- The edge width is the game's (4); mode 2 draws the fill, not a separate
  edge.
- Model mode depends on submitted meshes. Outline fill follows the
  engine's separate outline decision.
