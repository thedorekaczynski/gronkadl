# Item data

The [item generator](../tools/items.py) reads `scripts/abilities.vdata`,
`scripts/generic_data.vdata` and the English shop and event catalogs.
It gets item IDs from internal names. Shop labels are for display. Two
items with the same label can have different IDs and different effects.

## Check a game update

Run these from the project root with the game installed. No match is needed.

```powershell
python tools/items.py --snapshot build/items-before.json.gz
python tools/items.py --check --against build/items-before.json.gz --audit build/item-changes.md
```

Take the snapshot before updating the game and run the comparison after
the update. A directory containing exported `abilities.vdata` and
`generic_data.vdata` also works as the baseline. Without a baseline,
`--audit` lists the current catalog. The audit and snapshot options leave
the generated header alone. A failed table check still produces the report
if the installed files can be read.

`tools/build_watch.py` takes a snapshot and writes an item report with
each build check. A repeat check compares with the same earlier build.
The comparison includes nested modifiers, state masks, targeting, cooldowns,
trigger conditions and shop settings. A change to one of those can leave
the numeric table unchanged.

To regenerate the tables and check them against the installed files, run

```powershell
python tools/items.py
python tools/game_art.py
python tools/threats.py
python tools/particles.py
python tools/items.py --check
python tools/game_art.py --check
python tools/threats.py --check
python tools/particles.py --check
```

## Reading the results

- A Broker offer uses its Broker tier and the corresponding Broker price.
  A zero price is valid. A replacement item can exist without being offered.
- An ability property is a base value. The modifier that registers it
  determines when it applies. A distance with the `m` suffix keeps that
  unit in the item table. The threat table converts distances to game units.
- The active item section separates cast, projectile and aura targets.
  A cast mask alone does not tell which hero receives every modifier.
  Prediction requires an observable event for the hostile phase.
- The Spirit section traces both Broker offers and any linked items.
  White Elephant's Spirit bonus belongs to the temporary gift. The
  hatched form of Six Geese A-Laying loses the outgoing damage penalty.
- The report checks where each stat is registered against its conditional
  flag. It shows conflicts, missing registrations and imbue restrictions.
  A modifier on a frozen structure only changes that structure's stats.
- The shop descriptions explain effects such as the next cast from
  Wind-Up Toy, the two phases of Sugar Cookie and the per-ability stacks
  of Advent Calendar. Their base values alone cannot establish which
  bonuses were active for a particular shot.
- An effect that adds a weapon hit can produce a separate damage report.
  For example, Nutcracker changes scaling on its imbued ability and can
  add a weapon shot. Icicle Rounds has a cooldown on its piercing shot.
  Its bonus damage is not a flat addition to every cast.

## Assassinate

The mark and the shot use the game's evaluated ability properties, spirit
damage scale, resistance and barrier. Adding the catalog's spirit bonuses
again would count buffs twice. The estimate uses body damage and leaves
conditional extra hits out.

Two more terms come from the game's own sums over every modifier that
provides them, items, abilities, auras and upgrades alike
(`game/modifier_values`). The first is your `ALL_DAMAGE_MULTIPLIER` for the
shot on that target. Six Geese A-Laying's intrinsic penalty and the debuff Inhibitor puts
on you both count there. The second is what the target's
`ALL_DAMAGE_TAKEN_REDUCTION` leaves past the barrier, Long Winter's Nap
during sleep included. No item is listed for either: the game combines
them by its own stacking rules. While either can't be read, the estimate
is unavailable.

The listed item modifiers must be enabled on the pawn and match both the
item's ID and the modifier class. Santa's Suit protects its wearer during
Chimney-proof. A death-prevention state rules out a lethal mark while
active. The estimate does not assume a rescue will trigger just because a
hero owns an item. Wind-Up Toy's next-cast bonus makes the estimate
unavailable while it is bound to Assassinate (see
[Assassinate](abilities/hornet.md#4-assassinate-citadel_ability_hornet_snipe)).

While the target has a recognized temporary resistance modifier or a
reduction past the barrier, the estimate uses the current resistance stat.
A recent hit could predate the modifier or include the reduction already.
The client can only account for effects it can observe.
