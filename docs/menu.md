# The menu's design rules

The rules every page, card and setting follows, and what checks them. A
change that breaks one fails `tools/qa.ps1` (the harness's `design`
scenario) or is caught by reading its shots.

## Tokens

Every colour, size, font and duration comes from `ui/theme.h`: one
palette with one accent, sizes on a 2-unit grid in logical units, a font
per role (`F_Label` for row labels, `F_Value` for changing numbers) and
the motion time constants. No component carries a literal of its own.
The accent, density and opacity are settings, so the whole menu follows
them.

## Structure

- **Category, page, tab.** The rail holds categories, the column holds
  pages, a page with more than one tab shows a tab bar. A page with
  nothing to set doesn't exist: Heroes lists only heroes with an assist
  or an indicator. A hero's defensive ability is set on Combat / Dodge
  with the other defenses.
- **Two columns of cards.** The biggest card goes top left; the rest fill
  in beside it. Every page fits the menu's default size without
  scrolling.
- **A card is one feature.** Its title names the feature. Its first row
  is the feature's switch when it has one.
- **Primary on the card, secondary behind the gear.** What most people
  change stays on the card; what few do goes behind the gear on its
  switch. Display options (markers, circles, colours) sit under a
  Display heading in that gear.
- **The page follows you.** Opening Heroes, or changing heroes, selects
  the hero you play. Browsing another page stays where you put it until
  the hero changes.

## Controls

| Control | For | Rule |
|---|---|---|
| Switch | On or off | Its label is the thing that turns on. |
| Choice | One of a few named behaviours | Every option changes what happens. |
| Select | One of many | Same, with a list. |
| Slider | A number | It has help saying what moving it changes, and units. |
| Gear | Secondary settings of one row | Opens beside its row. |
| Status row | Something the player needs to act on | Plain words; raw values go to Developer. |

A limit another setting sets (Unsafe mode's) shows on the control it
limits: a slider ends at its cap, a locked option stays in its list,
greyed, with the reason as its tooltip, and can't be picked, from the row
or as a key's value. A value the menu shows is the value that applies.

A setting exists only when it changes something a player can see or
feel. Timing that has one right value (how long a press waits, how fast
the camera turns while assisting) is fixed in code and documented, not a
slider.

## Input

The menu and the assists work around the player, not the other way round.

- **A press the assist can't use belongs to the game.** No held key is
  ever needed to get normal input back. An assisted ability decides on
  its first press: aimed at an enemy hero, the assist takes it; aimed
  anywhere else, the game gets it unchanged.
- **A press the assist does take is either carried out or refused out
  loud.** A refusal shows a short reason by the crosshair ("No intercept",
  "Target immune") and the next press starts over.
- **Nothing is swallowed by something the player can't see.** A hero
  behind cover never blocks a press aimed elsewhere.
- **Aim moves aim, never the trigger.** pSilent changes where a shot
  goes, never whether or when it fires: every click fires the moment it's
  made (gk_tests checks that nothing in features/aim holds, releases or
  presses the attack). Only an option named for it may wait on a shot
  (Assassinate's hold until lethal).

## Copy

- Plain words a player uses. Say the thing or say nothing.
- Help is one or two sentences: what changes, then the exception if
  there is one.
- No em dash. No internals in the menu: addresses, offsets, field names,
  module names and library terms go to the log and the Developer pages.
- No wording that depends on who hosts the match or how the game was
  started.
- No instruction to hold a key to throw, cast or fire normally. An
  assist that needs one is built wrong.

## What checks it

`gk_harness <out> design` walks every setting and every page outside
Developer:

| Rule | Check |
|---|---|
| Fits without scrolling | Content overflow on every page and tab at the default size |
| Labels are readable | No row label is cut short |
| Sliders and lists explain themselves | Every Int, Float and Choice drawn on a page has help |
| Copy | No em dash and none of the banned phrases in any label, help or option |

`tools/check_copy.py` applies the same banned phrases to every string
literal in the product's source and the shipped scripts (notes, statuses,
notices the settings walk can't reach), and the held-key ones to the docs.

The banned phrases live in that scenario in `tools/harness.cpp`, one list
for both. Add to them when a new kind of mistake shows up; don't remove
one to make a change pass.

Everything else in this file is checked by reading the shots: the
harness renders every page and state to PNG, and `tools/qa.ps1` runs it
with the rest of the gate.
