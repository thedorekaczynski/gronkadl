# Ability values: where the current number comes from

Every number an ability shows in the game (Sleep Dagger's damage, Singularity's
radius) starts as text in the ability's VData (`m_mapAbilityProperties`,
`CitadelAbilityProperty_t::m_strValue`: "65", "8m") and reaches the game
through the client's property evaluator, which adds spirit power, upgrades,
items and buffs. `game/properties` reads it there. What follows is the
installed client.dll, read statically; what that can't prove is at the end.

## Property views

An ability class caches each property its own code reads in a view, 0xB0
bytes, built in the class's constructor by one initializer called with the
view, the owning ability, the property's name and a flag:

| offset | what |
|---|---|
| +0x10 | the owning ability's entity handle, built from its identity the way every `CHandle` is (-1 when the view has no entity) |
| +0x30 | the property's name: a `const char*` into the game's string pool (the pool keeps a hash in the four bytes before it) |
| +0x38 | the cached value, a float |
| +0x88 | the stamp of the owner's stats the cache was computed against |
| +0xAC | the cache byte: set when the value was computed with caching on |

The initializer appends the view to one global `CUtlVector` of view
pointers (count at +0, data at +8, allocation count at +0x10). A second
function finds a view in that array by pointer and moves the rest down: the
array holds only live views. A property the class's code never reads has no
view, so its only value is the VData's text.

Four more initializers fill the same array the same way; one of them keys the
view by a class name instead of an entity and leaves +0x10 at -1.

## The evaluator

`float evaluate(view, context)`, called with context 0:

1. refreshes the view;
2. when the cache byte is set, caching is on and the owner's stats stamp
   still matches +0x88, returns +0x38 as it is;
3. otherwise resolves +0x10 to the ability, computes the value (the VData's
   base, the upgrade bonuses, the scale function, the stat combine), stores it
   at +0x38 and returns it.

So +0x38 on its own can be stale: the evaluator decides. `properties::get`
always calls it, on the game thread, under the call guard.

## How it is found

By shape, each load (`game/layout.h`, "property views"):

- the initializer by its opening (the owner handle set to -1, then the rest
  cleared), checked to write the name at +0x30 and the owner at +0x10, and to
  append to an array whose allocation count sits 0x10 past its count;
- exactly one remover naming that array's count and data, or the array is
  not walked;
- the evaluator by its opening (the refresh, then the cache byte at +0xAC),
  checked to read the owner at +0x10 and to store the value at +0x38.

`gk_tests` runs the search on the installed client.dll and breaks each shape
in a copy to see it refused.

## Lookup

Views are indexed by owner handle, rebuilt when the array moves or changes
size and at least once a second. Before a view is evaluated it is checked to be
still at its index in the array and still that ability's; if not, the index is
rebuilt once.

The answer is marked:

- **Live** when the ability's owner (`m_hOwnerEntity`) is your hero's pawn;
- **Client** for another hero's ability: the evaluator runs on what the
  client has of that hero;
- **Formula** for another hero's ability the client has no entity of (below);
- **Base** when there is no view by that name, or nothing answered.

## Abilities with no entity

The server sends a player's ability entities to that player only. The other
players' abilities still have a number the game can compute: the evaluator's
own computation needs no entity, only a view with the property, the upgrade
bits and a stat context.

### What the evaluator computes

`CAbilityPropertyView::GetValueWithUpgrades(view, upgrade info, apply stats,
context)` (the name is in its profiler scope):

1. a view whose byte at +0x3D is set returns +0x38 as it is (a fixed value);
2. no property at +0x28: 0;
3. the property's `m_nRequiredUpgradeBits` not all within the upgrade bits:
   0 (the property belongs to an upgrade not bought);
4. the property's number with the upgrade bonuses those bits allow;
5. when the property has a scale function: the stats it needs, each from the
   game's stat calculator for the context, then the scale function over them;
6. a damage property marked `m_bDamageAffectedByEffectiveness` is multiplied
   by an effectiveness the view reaches through +0x8. The views the ability
   classes build leave +0x8 empty, so their values skip this step too.

The evaluator calls it with the upgrade info from
`CAbilityPropertyView::GetUpgradeInfoForAbility`:

- with an ability entity, the entity's `m_nUpgradeInfo`;
- without one, the controller's `PlayerDataGlobal_t::m_vecAbilityUpgradeState`,
  searched by `AbilityUpgradeState_t::m_ItemID` for the ability's id. It is
  sent for every player. An ability not listed has bits 1, no upgrades.

The upgrade bits are the high 16 bits of `m_nUpgradeInfo`. They are the
client's `EAbilityUpgradeBits` (its schema enum): `NOT_TRAINED` 0, `TRAINED`
1, `TIER_1` 2, `TIER_2` 4, `TIER_3` 8, `FULLY_UPGRADED` 15. The ESP's
upgrade pips count bits 1 to 3 (`properties::upgrade_tiers`).

### The stat context

The view's refresh builds the context once, copies its 0x48 bytes to +0x40,
and sets +0x3C so it never runs again:

- with an ability entity, from its owner (the pawn) and the ability;
- without one, `build(out, pawn, ability id)`: no context at all when the pawn
  has no `m_pModifierProp`, else the pawn's handle at +0x10, the ability's at
  +0x14 (-1 here) and the id at +0x1C.

The stat calculator resolves the handle at +0x10 and works on that entity's
`m_pModifierProp`: the same modifiers the client keeps for that hero.

The part from +0x10 is what the modifier value sums get. Where the game sums
them for a hit (the server's damage code, the client's read of the damage
taken reduction), a filler writes that part from the hit's damage info, at
these offsets into it: the attacker at +0, the ability at +4, the unit hit at
+8, the damage at +0x10 and the damage info itself at +0x28. The damage
multiplier also gets the id at +0xC
([Assassinate](hornet.md#4-assassinate-citadel_ability_hornet_snipe)).

### The ability's id and VData

An ability's id is the string token of its VData name (MurmurHash2 of the
lowercased name, the engine's seed). A capture of the stat calculator's
context while Ivy held her gun recorded 1961353863, the token of
`citadel_weapon_tengu_set`. The VData comes from the game's own lookup by
id, `(category, id)`. Ability VData is category 5, the value the refresh
passes, read from that call at load.

### Our view

A zeroed 0xB0-byte view with:

- the owner handle at -1;
- the ability's `CitadelAbilityProperty_t` at +0x28;
- +0x3C set, so the refresh does nothing;
- the context from `build`.

`GetValueWithUpgrades` then runs with that player's upgrade info and stats on.
The context is built once per ability and kept for its properties.

### How it is found

From the evaluator, each load (`game/layout.h`, "a value with no ability
entity"):

- **GetValueWithUpgrades**: the evaluator's call before its store. Checked to
  read +0x3D and +0x28 and the property's required bits at the schema's
  `m_nRequiredUpgradeBits`.
- **The refresh**: the evaluator's first call. Checked to skip on +0x3C, set
  it, and copy its context to +0x40.
- **In the refresh, the lookup by id**: checked to compare the VData's
  category, which comes from the same call.
- **In the refresh, the context builder**: checked to read the schema's
  `m_pModifierProp`.

`gk_tests` finds all four on the installed client.dll and breaks each check
in a copy to see it refused; the views keep working when only the formula is
refused.

### The check

Developer → Abilities → Formula check computes your own hero's values the
formula's way and compares each with the evaluator's. Where they agree, the
formula gives another hero what the client computes for its own; the first
value apart is logged.

## Not proven

- Whether another hero's items and buffs reach the client, and so whether a
  Client or Formula value matches the server's. Bots hold none in a sandbox
  match; until one does, those values are shown as the client's figure, not
  as the truth.
- That Formula values agree with the evaluator in a match: the Formula check
  hasn't run yet. The one difference in what the two compute is the ability's
  handle at context +0x14 (-1 here); whether the stat calculator reads it
  isn't proven statically.
