"""How every hero ability and active item reaches an enemy, from the installed game's own data.

    python tools/threats.py [--game <Deadlock folder>] [--cli <Source2Viewer-CLI.exe>]
    python tools/threats.py --check      exit 1 when the game's data differs from the table
    python tools/threats.py --check --audit build/dodge.md

Writes game/threats.generated.h, the table game/threats.cpp serves: for each
ability in every hero's kit (game/kit.h), then each active item the shop
sells that can reach an enemy hero, and each passive item whose proc leaves
a timer on its victim (game_art.TIMER_PROCS), how it gets to its victim, its timing
and size, what its modifiers do to whoever they land on, and what the game's
targeting lets through invulnerability. DELIVERY_OVERRIDES explains the
cases where the targeting flags disagree with the action.

From scripts/abilities.vdata:

  delivery   None      passive, self-only, or unable to affect an enemy hero
             LockOn    a lock that fills while it sees you (TimeToGainLockonStack)
             Homing    an entity projectile that tracks its target
                       (m_mapProjectileInfos: m_flSpeed > 0, m_flTrackingEndTime > 0)
             Projectile  an entity projectile flying on its own
             Bullet    fired as an ability bullet (PROJECTILE_FIRED_AS_BULLET,
                       or PROJECTILE with only a bullet record)
             Unit      on a unit picked at the cast (USE_INSTANT_CAST_UNIT_TARGET_UI),
                       or a TIMER_PROCS item's, on each enemy hero its proc picks
             Ground    at a point on the ground (GROUND, MINIMAP_GROUND)
             Around    around the caster (SELF, CUSTOM, DEPLOYED_OBJECT,
                       or an explicit caster circle with no targeting UI)
             Aimed     along or in front of the caster's aim: a line, cone or
                       sphere (the rest: NONE, or UNIT with NO_TARGET)
             Movement is a flag on any of these: the caster moves (MOVEMENT).
  timing     AbilityCastDelay, AbilityChannelTime (9999: until stopped)
  size       its reach (the largest of REACH: AbilityCastRange, else its own
             length, SlashLength, BeamLength), how wide it hits (the largest
             of RADII, or half of WIDTHS), the projectile's or bullet's speed
             and radius, the projectile's tracking time; a lock-on's time to
             lock (TimeToGainLockonStack) and its cone (LockonConeAngle)
  after      the seconds from going off, or the hit, to when it lands (the
             largest of AFTER: Knockdown's StunDelay, a DetonationDelay)
  effects    what it does to a hero it lands on, as bits: every
             MODIFIER_STATE_ its modifiers enable (m_nEnabledStateMask on any
             modifier subclass inside the ability; some may be the caster's
             own, a channel's self-slow), each effect property it sets
             above 0 (StunDuration, SleepDuration, LiftHeight, PullDistance;
             EFFECT_PROPERTIES), and the state a modifier class names when
             its code sets it with no mask in the data
             (modifier_citadel_silenced, a *_asleep, a *_root; CLASS_EFFECTS,
             not counting watchers, procs, auras or immunities)
  invulnerable  through: its target flags carry PENETRATE_INVULNERABLE, so
             its targeting takes an invulnerable unit; ignores: a modifier
             it applies carries MODIFIER_ATTRIBUTE_IGNORE_INVULNERABLE
  spell block  no_spell_block: its behaviours carry DONT_TRIGGER_SPELL_BLOCK,
             so Counterspell never blocks it; gated: GATED names the
             modifier the server applies first, and everything else it does
             depends on that one being created (the server's code, not the
             data). The data has to keep that modifier an ordinary debuff
             (no IGNORE_INVULNERABLE, debuff type not NO) and the ability
             without DONT_TRIGGER_SPELL_BLOCK or PENETRATE_INVULNERABLE, or
             the tool stops: the gate is the code's order, checked by hand.

Lengths are engine units (the data's metres x 39.37). Every number is the
VData's base, before spirit power, items and upgrades.

Needs ValveResourceFormat's CLI; the game is found through Steam
(tools/source2.py).
"""
from __future__ import annotations

import argparse
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import game_art  # noqa: E402  (the VPK path, the localization reader, the kit)
import items  # noqa: E402  (murmur2: the engine's token of a name)
import schema  # noqa: E402  (a record class's constructor defaults)
import source2  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
TABLE = ROOT / "game" / "threats.generated.h"
UNITS_PER_METRE = 39.37

# The states that stop or hold a hero, in the table's bit order (game/threats.h, Effect).
EFFECTS = [
    ("STUNNED", "Stun"),
    ("IS_ASLEEP", "Sleep"),
    ("SILENCED", "Silence"),
    ("DISARMED", "Disarm"),
    ("IMMOBILIZED", "Immobilize"),
    ("COMMAND_RESTRICTED", "Restrict"),
    ("HEXED", "Hex"),
    ("SLOWED", "Slow"),
    ("SILENCE_MOVEMENT_ABILITES", "NoMovement"),
    ("DASH_DISABLED_DEBUFF", "NoDash"),
    (None, "Lift"),
    (None, "Pull"),
    (None, "Tether"),
]
# Properties that say what lands on the victim, when set above 0.
EFFECT_PROPERTIES = {
    "StunDuration": "Stun", "StompStunDuration": "Stun", "WallStunDuration": "Stun",
    "SleepDuration": "Sleep", "MinimumSleepTime": "Sleep", "MinSleepTime": "Sleep",
    "SilenceDuration": "Silence", "SilenceOnHeavyDuration": "Silence",
    "DisarmDuration": "Disarm",
    "ImmobilizeDuration": "Immobilize", "RootDuration": "Immobilize", "PetrifyDuration": "Immobilize",
    "FreezeDuration": "Immobilize",
    "HexDuration": "Hex",
    "RestrictionDuration": "Restrict",
    "LiftHeight": "Lift",
    "PullDistance": "Pull", "PullDuration": "Pull",
}
# A modifier class whose code sets a state the data's mask doesn't show (the
# shared modifier_citadel_silenced, Sleep Dagger's _asleep): the state its name
# says. The first word that matches decides.
CLASS_EFFECTS = [
    (re.compile(r"silenc"), "Silence"),
    (re.compile(r"stun|knockdown"), "Stun"),
    (re.compile(r"sleep"), "Sleep"),
    (re.compile(r"disarm"), "Disarm"),
    (re.compile(r"immobiliz|_root\b|_root_|freeze|petrify"), "Immobilize"),
    (re.compile(r"hex"), "Hex"),
    (re.compile(r"_lift\b|psychiclift"), "Lift"),
]
# Not the victim's state: the area that applies it, the item's passive proc
# and its watcher, a stack building up to it, an immunity after it.
NOT_THE_STATE = re.compile(r"aura|proc|watcher|buildup|immun|exploding|contraptions$")
# How far it reaches from the caster: the largest of these it sets.
REACH = ("AbilityCastRange", "Range", "SlashLength", "BeamLength", "PathLength", "StompRange", "DashRange",
         "MeleeAttackLength", "ZombieWallLength")
# How wide it hits: the largest radius, or half the largest width.
RADII = ("Radius", "AbilityRadius", "AoERadius", "ExplodeRadius", "ImpactRadius", "DamageRadius", "SlamRadius",
         "ExplosionRadius", "BlastRadius", "PullRadius", "SlashRadius", "DashRadius", "ChargeRadius", "LeapRadius",
         "VacuumRadius", "WaveEndRadius", "ShockRadius", "KnockupRadius", "MeleeRadius", "OnLandDamageRadius")
WIDTHS = ("BeamWidth", "PathWidth", "StompWidth", "KnightChargeWidth", "InitialWidth", "TimeWallWidth")
# Seconds between going off (or the hit) and when it lands: the largest it sets.
AFTER = ("StunDelay", "ExplodeDelay", "DetonationDelay", "ShockDelay", "LiftInitialDelay", "LightningStrikeDelay")
ENEMY_HEROES = {"HERO_ENEMY", "ALL_ENEMY", "HERO", "ALL"}
DELIVERY_OVERRIDES = {
    # CCitadel_Ability_PsychicLift: the target is picked as the cast starts and
    # lifted when the cast delay ends, with no re-check; its projectile record
    # is only the trail drawn to the target, not something that can miss.
    "citadel_ability_psychic_lift": "Unit",
    # Majestic Leap has ALL_ENEMY and unused landing fields. The active
    # launches the owner and grants a barrier. The recast only descends.
    # Other movement casts can affect enemies, including Phantom Strike.
    "upgrade_rocket_booster": "None",
    # The enemy search affects the wake-up cooldown. Only the owner sleeps.
    "upgrade_long_winters_nap": "None",
    # The blast is a spread of pellets along the aim. The launch is the owner's.
    "upgrade_popgun": "Aimed",
    # SELF with an ALL mask. Stealth, sprint and the upgraded dispel affect Haze.
    "ability_smoke_bomb": "None",
    # Ava swaps form and builds speed. The self target does not emit a pulse.
    "ability_nano_catform": "None",
    # Each scarab goes out through the server's ability-bullet helper (the one
    # Pulse Grenade and Hornet Chain use), at the weapon record's speed, size
    # and gravity. The projectile record is never launched.
    "mirage_fire_beetles": "Bullet",
    # The queen is a chess piece unit summoned at the ground target, not a
    # projectile: its projectile record is never launched.
    "ability_chessmaster_queen": "Ground",
    # Grapple Arm: every cast goes out as an ability bullet at the weapon
    # record's speed, size and gravity (0); the projectile record (gravity
    # 0.05) is not what flies.
    "citadel_ability_hook": "Bullet",
    # Enchanter's Satchel: its channel's end (CCitadel_Ability_Synth_Pulse,
    # the channel-end hook) hits every enemy within Radius of the caster's
    # feet; nothing goes along the aim.
    "synth_pulse": "Around",
    # Rabbit Hex: the cast delay's end makes an area at the cast's ground
    # point that hexes after DetonationDelay; its projectile record is never
    # launched.
    "ability_magician_animalhexarea": "Ground",
    # Still Life: the stun lands on the hero picked at the cast when the
    # channel ends (CHANNEL_TIMERS); its tracked projectile record flies
    # only with m_bShouldUseProjectiles, which the data keeps off.
    "ability_artist_tether": "Unit",
    # Apollo (CUED). Disengaging Sigil explodes in a sphere placed along the
    # caster's view from his camera; Flawless Advance stabs along his aim at
    # the release; Itani Lo Sahn dashes along his aim and hits within
    # DashRadius of the path; Riposte's counter-attack dashes at one enemy
    # it deflected.
    "ability_fencer_throwblade": "Aimed",
    "ability_fencer_lunge": "Aimed",
    "ability_fencer_ultimate": "Aimed",
    "ability_fencer_riposte": "Unit",
}

# A channel on one hero picked at the cast that ends in its hit. The
# server's channel-start hook gives the victim the timer modifier (the first
# field) for the caster's channel time, items included, and the channel's
# end lands the hit (CCitadel_Ability_Artist_Tether: when the channel ran
# out and the caster still has the victim in sight, m_StunModifier for
# StunDuration and Damage, applied directly; the timer is removed either
# way, and losing sight for m_flBuildupGracePeriod ends the channel early).
# The data must keep the hit direct (no projectile), the timer's length the
# channel's (not reducible), the hit's modifier (the second field) an
# ordinary debuff, and the timer's class made by this ability alone, since
# game/modifiers reads it by class; check_channel_timers stops the tool
# otherwise.
CHANNEL_TIMERS = {"ability_artist_tether": ("m_BuildupModifier", "m_StunModifier")}

# Admission is by hostile phase, independent of the target mask or the
# presence of a projectile record. A targeted teleport has no measured
# advance cue, even if its record lists a cast delay.
#
# Direct: a shot that flies on its own and lands on what it touches. Its
# flight is observed (the projectile entity, or the bullet's fire event)
# and flown forward along its velocity and gravity, so the rule is the
# data's: no homing, no unit pick, no caster movement, no area, nothing
# after the touch, and no behaviour that ends it other than a touch.
NOT_TOUCH = {"StickToWorld", "StickToTarget", "OnlyTouchWorld", "DetonateOnLifetimeExpire",
             "StartDetonateTimeOnHitWorld", "StartDetonateTimeOnHitTarget", "DisableTouchOnHit"}
# Its bullet record describes the gun it buffs: the shots are the hero's
# weapon bullets, never an ability bullet (Slam Fire, in the server's code).
GUN_BUFFS = {"ability_werewolf_unloadgun"}
# Blast: a shot whose contact with an enemy unit or the world explodes at
# that point, at once, with the ability's Radius. Reviewed one by one in
# the server's code (docs/dodge.md, Blasts); the data must still say so.
# True: the blast is the server's bullet removal, so it also goes off where
# the flight ends in the open (its range or lifetime). False: only a touch.
BLAST = {
    "ability_familiar_ability02": False,             # Pillow Toss: the projectile's detonate on touch
    "ability_ice_grenade": True,                     # Frost Grenade: BULLET_REMOVED
    "citadel_ability_chrono_pulse_grenade": True,    # Pulse Grenade: the first pulse, on BULLET_REMOVED
    "ability_viper_petrifybola": False,              # Petrifying Bola: ABILITY_AS_BULLET_HIT only
    "ability_magician_magicbolt": True,              # Vexing Bolt: the projectile's detonate on touch and at its lifetime's end
    "ability_warden_crowd_control": True,            # Alchemical Flask: the class's touch handler explodes on any contact
}
BLAST_ENDS = {"DetonateOnHitTarget", "DetonateOnHitWorld"}
# A blast whose touch is the projectile class's own handler, not a
# DetonateOnHit flag: Alchemical Flask's OnTouch explodes it on any contact.
TOUCH_BLASTS = {"ability_warden_crowd_control"}
# A projectile whose ability targets a unit but whose first flight goes
# straight down the aim: Vexing Bolt's launch always takes the eye trace's
# point; only its recast steers a live bolt at the cast's unit.
STRAIGHT_FIRST = {"ability_magician_magicbolt"}
# Paradox's Kinetic Carbine: the cast makes the charge's particle on her for
# every player, and it lasts until her next gun bullet (the shot, at any
# moment) or the charge's end; that bullet then crosses its range in a few
# ms. Its speed, range and gravity are her gun's (charged_shot).
CHARGED = {"citadel_ability_chrono_kinetic_carbine"}
# Projectile classes the server builds on CCitadelTrackedProjectile (its
# RTTI): they steer at their target for their whole life when the tracking
# time is 0. Chain Gang's chain is one.
TRACKED_CLASSES = {"citadel_tracked_projectile", "punkgoat_tether_projectile"}
TRACKED = {
    "upgrade_glitch", "upgrade_greater_withering_whip", "upgrade_withering_whip",
    "upgrade_containment", "upgrade_focus_lens", "upgrade_rupture", "upgrade_spirit_sap",
}

# Abilities whose first modifier gates the rest, by the field holding it.
# Hotel Guest: the cast tick's OnChannelStart applies m_FreezeModifier to the
# victim and returns before any other hotel step when the creation is
# prevented (invulnerable, a spell block, unstoppable against its
# COMMAND_RESTRICTED); the later modifiers carry IGNORE_INVULNERABLE but are
# never applied without it.
GATED = {"ability_doorman_hotel": "m_FreezeModifier"}


def gated(name: str, b: dict, bits: set[str], flags: set[str]) -> bool:
    """Whether GATED's gate still holds in the data; stops the tool when it doesn't."""
    field = GATED.get(name)
    if not field:
        return False
    gate = b.get(field)
    problems = []
    if not isinstance(gate, dict) or not str(gate.get("_class", "")).startswith("modifier_"):
        problems.append(f"{field} is not a modifier")
    else:
        if "MODIFIER_ATTRIBUTE_IGNORE_INVULNERABLE" in str(gate.get("m_nAttributes", "")):
            problems.append(f"{field} lands through invulnerability")
        if str(gate.get("m_eDebuffType", "")).endswith("_NO"):
            problems.append(f"{field} is not a debuff")
    if "DONT_TRIGGER_SPELL_BLOCK" in bits:
        problems.append("it no longer triggers a spell block")
    if "PENETRATE_INVULNERABLE" in flags:
        problems.append("its targeting takes invulnerable heroes")
    if problems:
        raise SystemExit(f"{name}: GATED no longer holds: " + "; ".join(problems) +
                         ". Check the server's code again and update GATED.")
    return True


# Only the delayed phase of these abilities has a usable observation.
# Predictor, initial delivery, countdown property, effect radius.
TIMED = {
    "citadel_ability_static_charge": ("Charge", "Unit", "ShockDelay", "ShockRadius"),
    "citadel_ability_sticky_bomb": ("Sticky", "Projectile", "FuseTime", "Radius"),
    "ability_fire_bomb": ("Combustion", "Around", "ExplodeDelay", "Radius"),
    "ability_viper_venom": ("Venom", "Unit", "VenomDuration", None),
    "ability_warden_lock_down": ("Escape", "Unit", "EscapeTime", "EscapeRange"),
    "ability_unicorn_luminousstrike": ("Daggers", "Ground", "PreExplosionDuration", "ExplosionRadius"),
    # The timer on the victim is modifier_ultimate_burst_delayed_effect, its
    # length DelayBeforeStun and not reducible (game_art.TIMER_PROCS).
    "upgrade_ultimate_burst": ("Timer", "Unit", "DelayBeforeStun", None),
    # The timer on the victim is the channel's (CHANNEL_TIMERS): its base
    # length, which the caster's duration items only lengthen.
    "ability_artist_tether": ("Timer", "Unit", "AbilityChannelTime", None),
}


# Pulse: one hit on every enemy within the radius of the caster, checked once
# when the cast delay ends (or, with a channel, when the channel does; it can
# be cut short, so from the channel's start). Each checked in the server's
# code (docs/dodge.md, Leaving an impact area); the data must still put it
# around the caster with a delay and a radius.
CIRCLES = game_art.CASTER_CIRCLES | {
    "ability_werewolf_cripplingslash",   # the cast's completion: SlashRadius around the caster's body
    "synth_pulse",                       # the channel's end: Radius around the caster's feet
}
# Spot: one hit on every enemy within the radius of the point the cast was
# aimed at on the ground, `after` seconds after the cast delay ends (the
# point is the ability's cast info, set before the delay starts).
SPOTS = {
    "ability_bookworm_aoemagic",         # the delay's end leaves an area that goes off after DetonationDelay
    "upgrade_icicle_drop",               # the cast drops an icicle that lands after its delay
    "ability_magician_animalhexarea",    # the delay's end leaves an area that hexes after DetonationDelay
}
# Cued: the hit comes a time the server's code fixes after a cue every
# player is sent (a particle) or the match server's own state shows,
# reviewed one by one (docs/dodge.md, Apollo). FENCER holds the numbers of
# the data those times and shapes rest on.
CUED = {"ability_fencer_throwblade", "ability_fencer_riposte", "ability_fencer_lunge", "ability_fencer_ultimate"}
# Apollo's numbers (game/threats.h, Fencer): field, ability, property, and
# whether to add every upgrade's bonus to it (a reach: the client isn't sent
# which upgrades an enemy bought, so the most it can be).
FENCER = [
    ("sigil_delay", "ability_fencer_throwblade", "AbilityCastDelay"),
    ("sigil_radius", "ability_fencer_throwblade", "SigilRadius"),
    ("riposte_window", "ability_fencer_riposte", "ParryWindow"),
    ("riposte_grace", "ability_fencer_riposte", "DashGraceWindow"),
    ("riposte_speed", "ability_fencer_riposte", "DashSpeed"),
    ("riposte_radius", "ability_fencer_riposte", "DashRadius"),
    ("riposte_range", "ability_fencer_riposte", "AbilityCastRange"),
    ("lunge_delay", "ability_fencer_lunge", "AbilityCastDelay"),
    ("lunge_dash_speed", "ability_fencer_lunge", "DashSpeed"),
    ("lunge_dash_range", "ability_fencer_lunge", "DashRange"),
    ("lunge_hold_min", "ability_fencer_lunge", "HoldDurationMin"),
    ("lunge_hold_max", "ability_fencer_lunge", "HoldDurationMax"),
    ("lunge_length", "ability_fencer_lunge", "SlashLength"),
    ("lunge_radius", "ability_fencer_lunge", "SlashRadius"),
    ("lunge_attack_speed", "ability_fencer_lunge", "AttackingDashSpeed"),
    ("lunge_attack_base", "ability_fencer_lunge", "AttackDashRange"),
    ("lunge_attack_range", "ability_fencer_lunge", "AttackDashRange", True),
    ("lunge_settle", "ability_fencer_lunge", "m_flPostAttackDuration"),
    ("ult_delay", "ability_fencer_ultimate", "AbilityCastDelay"),
    ("ult_range", "ability_fencer_ultimate", "DashRange", True),
    ("ult_radius", "ability_fencer_ultimate", "DashRadius"),
    ("ult_speed", "ability_fencer_ultimate", "DashSpeed"),
]


def prediction(r: dict) -> str:
    name, delivery = r["id"], r["delivery"]
    if name in CUED:
        return "Cued" if delivery in ("Aimed", "Unit") else "Unsupported"
    if name in TIMED:
        model, expected, _, radius = TIMED[name]
        if delivery == expected and r["after"] > 0 and (not radius or r["radius"] > 0):
            return model
        return "Unsupported"
    flies = delivery in ("Projectile", "Bullet") and name not in GUN_BUFFS and not (
        r["unit_pick"] or r["tracking"] or r["after"] or r["movement"] or r["speed"] <= 0)
    if name in BLAST:
        ends = r["behaviors"] & BLAST_ENDS if delivery == "Projectile" and name not in TOUCH_BLASTS else BLAST_ENDS
        # One that also goes off where its flight ends may carry the lifetime's detonate.
        stops = r["behaviors"] & NOT_TOUCH
        if BLAST[name]:
            stops = stops - {"DetonateOnLifetimeExpire"}
        if flies and r["radius"] > 0 and ends and not stops:
            return "Blast"
        return "Unsupported"
    if name in CHARGED:
        return "Charged" if r["charge"] > 0 and r["speed"] > 0 and r["size"] > 0 else "Unsupported"
    if flies and not r["radius"] and r["size"] > 0 and r["touch"] and not (r["behaviors"] & NOT_TOUCH):
        return "Direct"
    if name in TRACKED and r["item"] and delivery == "Homing" and r["speed"] > 0:
        return "TrackedItem"
    if name == "citadel_ability_psychic_lift" and delivery == "Unit" and r["delay"] > 0:
        return "SelectedLift"
    if name in CIRCLES and delivery == "Around" and r["delay"] > 0 and r["radius"] > 0 and not r["movement"]:
        return "Pulse"
    if name in SPOTS and delivery == "Ground" and r["after"] > 0 and r["radius"] > 0 and not r["movement"]:
        return "Spot"
    if name == "ability_blood_bomb" and delivery == "Projectile" and r["after"] > 0 and r["radius"] > 0:
        return "ArmedBlast"
    if name == "citadel_ability_hornet_chain" and delivery == "Bullet" and r["speed"] > 0 and r["radius"] > 0:
        return "Stake"
    return "Unsupported"


def strip(value, prefix: str) -> set[str]:
    return {x.strip().replace(prefix, "") for x in str(value or "").split("|") if x.strip()}


def number(text) -> float | None:
    """A property's text as a number: "8m" in units, "0.45" as is, "" or a formula as None."""
    s = str(text or "").strip()
    m = re.fullmatch(r"(-?\d+(?:\.\d+)?|-?\.\d+)\s*(m?)", s)
    if not m:
        return None
    v = float(m.group(1))
    return v * UNITS_PER_METRE if m.group(2) == "m" else v


# The value a record holds for a key its data leaves out: its class
# constructor's (server.dll's CCitadelWeaponInfo and CCitadelProjectileVData).
# build() reads the constructors again and stops when one moved.
WEAPON = {"m_flBulletGravityScale": 1.0, "m_flBulletRadius": 0.0}
PROJECTILE = {"m_flGravityScale": 1.0, "m_flTriggerRadius": 1.5}
DEFAULTS = {"CCitadelWeaponInfo": WEAPON, "CCitadelProjectileVData": PROJECTILE}
# Projectile classes that set their own move type (MOVETYPE_CUSTOM) and move
# themselves: gravity doesn't fly them (Luggage Cart).
SELF_MOVED = {"projectile_doorman_cart_projectile"}
# Every ability inherits common_properties' bullet record, which sets nothing
# but a speed. It describes no bullet the ability fires.
INHERITED_BULLET = {"m_flBulletSpeed"}


def field(rec: dict, key: str, defaults: dict) -> float:
    """The record's number for `key`: as written (an explicit 0 stays 0), else its constructor's."""
    if key not in rec:
        return defaults[key]
    v = number(rec[key])
    if v is None:
        raise SystemExit(f"{key} = {rec[key]!r} is not a number: has the format changed?")
    return v


def check_defaults(game: Path) -> None:
    """Stop unless every constructor default above is what server.dll's constructor stores."""
    image = schema.Image(schema.module_path(game, "server.dll"))
    for cls, values in DEFAULTS.items():
        for key, want in values.items():
            got = struct.unpack("<f", schema.default(image, cls, key))[0]
            if abs(got - want) > 1e-6:
                raise SystemExit(f"{cls}.{key}: the constructor stores {got}, not {want}: update DEFAULTS")


def classes(node, out: dict[str, int]) -> None:
    """How often each modifier class is named anywhere under `node`."""
    if isinstance(node, dict):
        cls = node.get("_class")
        if isinstance(cls, str) and cls.startswith("modifier_"):
            out[cls] = out.get(cls, 0) + 1
        for v in node.values():
            classes(v, out)
    elif isinstance(node, list):
        for v in node:
            classes(v, out)


def check_channel_timers(data: dict) -> None:
    """Stop unless the data still holds what CHANNEL_TIMERS rests on."""
    for name, (timer_field, hit_field) in CHANNEL_TIMERS.items():
        b = data.get(name)
        if not isinstance(b, dict):
            raise SystemExit(f"{name}: not in abilities.vdata: update CHANNEL_TIMERS")
        bits = strip(b.get("m_AbilityBehaviorsBits"), "CITADEL_ABILITY_BEHAVIOR_")
        flags = strip(b.get("m_nAbilityTargetFlags"), "CITADEL_UNIT_TARGET_FLAG_")
        timer, hit = b.get(timer_field), b.get(hit_field)
        problems = []
        # The parser keeps KV3's booleans as their words.
        if str(b.get("m_bShouldUseProjectiles", "false")) != "false":
            problems.append("its hit flies as a projectile")
        if "CHANNELLED" not in bits or (prop(b, "AbilityChannelTime") or 0) <= 0:
            problems.append("it is not a channel")
        if not isinstance(timer, dict) or not str(timer.get("_class", "")).startswith("modifier_"):
            problems.append(f"{timer_field} is not a modifier")
        else:
            if str(timer.get("m_bDurationReducible")) != "false":
                problems.append(f"{timer_field}'s length can be cut")
            counts: dict[str, int] = {}
            for other in data.values():
                classes(other, counts)
            if counts.get(timer["_class"], 0) != 1:
                problems.append(f"{timer['_class']} is made elsewhere too")
        if not isinstance(hit, dict) or not str(hit.get("_class", "")).startswith("modifier_"):
            problems.append(f"{hit_field} is not a modifier")
        elif "MODIFIER_ATTRIBUTE_IGNORE_INVULNERABLE" in str(hit.get("m_nAttributes", "")) or \
                str(hit.get("m_eDebuffType", "")).endswith("_NO"):
            problems.append(f"{hit_field} is not an ordinary debuff")
        if "DONT_TRIGGER_SPELL_BLOCK" in bits or "PENETRATE_INVULNERABLE" in flags:
            problems.append("a spell block no longer stops it")
        if problems:
            raise SystemExit(f"{name}: CHANNEL_TIMERS no longer holds: " + "; ".join(problems) +
                             ". Check the server's code again and update CHANNEL_TIMERS.")


def prop(b: dict, key: str) -> float | None:
    p = (b.get("m_mapAbilityProperties") or {}).get(key)
    return number(p.get("m_strValue")) if isinstance(p, dict) else None


def walk(node):
    """Every dict inside `node`, itself included."""
    if isinstance(node, dict):
        yield node
        for v in node.values():
            yield from walk(v)
    elif isinstance(node, list):
        for v in node:
            yield from walk(v)


def modifiers(b: dict):
    """Every modifier subclass inside the ability (a dict whose _class starts with modifier_)."""
    for d in walk(b):
        if str(d.get("_class", "")).startswith("modifier_"):
            yield d


def class_effect(cls: str) -> set[str]:
    """The state a modifier class's name says it sets on its victim, if any."""
    if NOT_THE_STATE.search(cls):
        return set()
    for pattern, name in CLASS_EFFECTS:
        if pattern.search(cls):
            return {name}
    return set()


def projectile(b: dict) -> dict | None:
    """The entity projectile it fires: the first projectile record with a speed."""
    for key, info in (b.get("m_mapProjectileInfos") or {}).items():
        if isinstance(info, dict) and (number(info.get("m_flSpeed")) or 0) > 0:
            return info
    return None


def bullet(b: dict) -> dict | None:
    """The ability bullet it fires: its primary weapon record, unless that is
    only the record every ability inherits."""
    infos = b.get("m_mapWeaponInfos") or {}
    info = infos.get("primary") if isinstance(infos.get("primary"), dict) else next(
        (v for v in infos.values() if isinstance(v, dict)), None)
    return None if info is not None and set(info) <= INHERITED_BULLET else info


def row(a: dict, b: dict) -> dict:
    bits = strip(b.get("m_AbilityBehaviorsBits"), "CITADEL_ABILITY_BEHAVIOR_")
    act = str(b.get("m_eAbilityActivation", "")).replace("CITADEL_ABILITY_ACTIVATION_", "")
    loc = str(b.get("m_eAbilityTargetingLocation", "")).replace("CITADEL_ABILITY_TARGETING_LOCATION_", "")
    targets = strip(b.get("m_nAbilityTargetTypes"), "CITADEL_UNIT_TARGET_")
    flags = strip(b.get("m_nAbilityTargetFlags"), "CITADEL_UNIT_TARGET_FLAG_")
    proj, bul = projectile(b), bullet(b)
    # Tracked item projectiles commonly omit the optional tracking timeout.
    homing = proj is not None and (proj.get("_class") in TRACKED_CLASSES or
                                   (number(proj.get("m_flTrackingEndTime")) or 0) > 0)
    fired_as_bullet = "PROJECTILE_FIRED_AS_BULLET" in bits
    if a["id"] in game_art.TIMER_PROCS and act == "PASSIVE" and targets & ENEMY_HEROES:
        # No cast: its proc lands on each enemy hero its owner's hit picks.
        delivery = "Unit"
    elif act == "PASSIVE" or not (targets & ENEMY_HEROES):
        delivery = "None"
    elif prop(b, "TimeToGainLockonStack") is not None:
        delivery = "LockOn"
    elif fired_as_bullet:
        delivery = "Bullet"
    elif proj is not None:
        delivery = "Homing" if homing else "Projectile"
    elif "PROJECTILE" in bits and bul is not None:
        delivery = "Bullet"
    elif "USE_INSTANT_CAST_UNIT_TARGET_UI" in bits:
        delivery = "Unit"
    elif loc in ("GROUND", "MINIMAP_GROUND"):
        delivery = "Ground"
    elif loc in ("SELF", "CUSTOM", "DEPLOYED_OBJECT") or (loc == "NONE" and a["id"] in game_art.CASTER_CIRCLES):
        delivery = "Around"
    else:
        delivery = "Aimed"
    if delivery != "None":
        delivery = DELIVERY_OVERRIDES.get(a["id"], delivery)
    speed = radius = tracking = gravity = 0.0
    touch = False   # the record writes its own contact size
    behaviors: set[str] = set()
    if delivery in ("Homing", "Projectile") and proj is not None:
        speed = number(proj.get("m_flSpeed")) or 0
        radius = field(proj, "m_flTriggerRadius", PROJECTILE)
        touch = "m_flTriggerRadius" in proj
        tracking = number(proj.get("m_flTrackingEndTime")) or 0
        # A homing one steers at its target; a self-moved one isn't flown by gravity.
        if delivery == "Projectile" and proj.get("_class") not in SELF_MOVED:
            gravity = field(proj, "m_flGravityScale", PROJECTILE)
    elif delivery == "Bullet" and bul is not None:
        speed = number(bul.get("m_flBulletSpeed")) or 0
        radius = field(bul, "m_flBulletRadius", WEAPON)
        touch = "m_flBulletRadius" in bul
        gravity = field(bul, "m_flBulletGravityScale", WEAPON)
    # A bullet can carry a projectile record too: how it ends is still said there.
    if proj is not None:
        behaviors = strip(proj.get("m_nBehaviors"), "PBF_")
    states, ignores = set(), False
    named = set()
    for m in modifiers(b):
        if m.get("_class") in ("modifier_ugly_sweater_wearer", "modifier_long_winters_nap_asleep"):
            continue
        states |= strip(m.get("m_nEnabledStateMask"), "MODIFIER_STATE_")
        if "MODIFIER_ATTRIBUTE_IGNORE_INVULNERABLE" in str(m.get("m_nAttributes", "")):
            ignores = True
        named |= class_effect(str(m.get("_class", "")))
    named |= {EFFECT_PROPERTIES[k] for k in (b.get("m_mapAbilityProperties") or {})
              if k in EFFECT_PROPERTIES and (prop(b, k) or 0) > 0}
    effects = [name for state, name in EFFECTS if (state and state in states) or name in named]
    radii = [v for v in (prop(b, k) for k in RADII) if v] + [v / 2 for v in (prop(b, k) for k in WIDTHS) if v]
    # A cast range of 1 is a placeholder, not a reach (Slam Fire's gun).
    reach = [v for v in (prop(b, k) for k in REACH) if v and v > 1]
    after = [v for v in (prop(b, k) for k in AFTER) if v and v > 0]
    if b.get("m_eChristmasBrokerTier"):
        # The trigger area of a placed trap and its time to arm are not
        # the radius and flight time of its delivery projectile.
        if prop(b, "ImpactDelay"):
            after.append(prop(b, "ImpactDelay"))
        if prop(b, "TetherRadius") and "Tether" not in effects:
            effects.append("Tether")
        if prop(b, "BlastRange"):
            reach.append(prop(b, "BlastRange"))
        if prop(b, "MaxWidth"):
            radii.append(prop(b, "MaxWidth") / 2)
        if (prop(b, "KnockUpDuration") or prop(b, "AirTime")) and "Lift" not in effects:
            effects.append("Lift")
        if prop(b, "SlowPercent") and "Slow" not in effects:
            effects.append("Slow")
    if a["id"] in TIMED:
        _, _, time_key, radius_key = TIMED[a["id"]]
        after = [prop(b, time_key) or 0]
        radii = [prop(b, radius_key) or 0] if radius_key else []
    if a["id"] in CHANNEL_TIMERS:
        # Its PullDistance pulls only with the timer's m_bPullOnFull set.
        timer = b.get(CHANNEL_TIMERS[a["id"]][0]) or {}
        if str(timer.get("m_bPullOnFull")) != "true" and "Pull" in effects:
            effects.remove("Pull")
    if a["id"] == "ability_blood_bomb":
        behavior = strip((proj or {}).get("m_nBehaviors"), "PBF_")
        if {"StickToWorld", "StartDetonateTimeOnHitWorld"} <= behavior:
            after = [prop(b, "ArmingDuration") or 0]
    if a["id"] == "citadel_ability_hornet_chain":
        radii = [prop(b, "CaptureRadius") or 0]
        # A spare disarm modifier exists even with HasDisarm disabled.
        effects = ["Tether"] + (["Disarm"] if (prop(b, "HasDisarm") or 0) > 0 else [])
    if a["id"] == "ability_fencer_throwblade":
        # The explosion applies m_DisarmModifier only for a DisarmDuration
        # above 0, and m_DebuffModifier (a slow with no state in the data)
        # by SlowPercent.
        radii = [prop(b, "SigilRadius") or 0]
        effects = [e for e in effects if e != "Disarm" or (prop(b, "DisarmDuration") or 0) > 0]
        if (prop(b, "SlowPercent") or 0) > 0 and "Slow" not in effects:
            effects.append("Slow")
    return dict(id=a["id"], token=items.murmur2(a["id"].lower().encode()), delivery=delivery,
                movement="MOVEMENT" in bits, channelled="CHANNELLED" in bits,
                ultimate=b.get("m_eAbilityType") == "EAbilityType_Ultimate",
                item=b.get("m_eAbilityType") == "EAbilityType_Item",
                delay=max(prop(b, "AbilityCastDelay") or 0, 0), channel=max(prop(b, "AbilityChannelTime") or 0, 0),
                range=max(reach) if reach else 0, radius=max(radii) if radii else 0,
                speed=speed, size=radius, touch=touch, tracking=tracking, gravity=max(gravity, 0), behaviors=behaviors,
                charge=max(prop(b, "MaxChargeDuration") or 0, 0),
                lock=max(prop(b, "TimeToGainLockonStack") or 0, 0), cone=max(prop(b, "LockonConeAngle") or 0, 0),
                after=max(after) if after else 0, effects=effects,
                unit_pick=delivery in ("Projectile", "Bullet") and a["id"] not in STRAIGHT_FIRST and (
                    "USE_INSTANT_CAST_UNIT_TARGET_UI" in bits or loc == "UNIT"),
                through="PENETRATE_INVULNERABLE" in flags, ignores=ignores,
                no_spell_block="DONT_TRIGGER_SPELL_BLOCK" in bits, gated=gated(a["id"], b, bits, flags))


def guns_of(heroes_text: str) -> dict[str, str]:
    """Each hero's gun (ESlot_Weapon_Primary), by hero code: a charged shot rides its bullet."""
    guns = {}
    for code, block in game_art.heroes(heroes_text):
        m = re.search(r'^\t\t\tESlot_Weapon_Primary = "([^"]+)"', block, re.M)
        if m:
            guns[code] = m.group(1)
    return guns


def charged_shot(r: dict, b: dict, gun: dict | None) -> None:
    """A charged shot is the owner's next gun bullet with the ability's radius
    (BulletRadiusOverride); its speed, range and gravity are the gun's."""
    info = bullet(gun) if isinstance(gun, dict) else None
    if info is None:
        return
    r["speed"] = number(info.get("m_flBulletSpeed")) or 0
    r["size"] = prop(b, "BulletRadiusOverride") or field(info, "m_flBulletRadius", WEAPON)
    r["range"] = number(info.get("m_flRange")) or 0
    r["gravity"] = max(field(info, "m_flBulletGravityScale", WEAPON), 0)


DASH_CUT = "MODIFIER_VALUE_MOVEMENT_GROUND_DASH_REDUCTION_PERCENT"


def dash_sources(data: dict) -> dict[str, float]:
    """Bound each source over all upgrade levels. Positive bonuses aren't slows."""
    cuts = {}
    for name, b in data.items():
        if not isinstance(b, dict):
            continue
        props = b.get("m_mapAbilityProperties") or {}
        for key, p in props.items():
            if not (isinstance(p, dict) and p.get("m_eProvidedPropertyType") == DASH_CUT):
                continue
            total = number(p.get("m_strValue")) or 0
            worst = max(0, -total)
            for up in b.get("m_vecAbilityUpgrades") or []:
                for pu in (up or {}).get("m_vecPropertyUpgrades") or []:
                    if isinstance(pu, dict) and pu.get("m_strPropertyName") == key:
                        total += number(pu.get("m_strBonus")) or 0
                worst = max(worst, -total)
            if worst:
                cuts[name] = min(100, max(worst, cuts.get(name, 0)))
    return cuts


def dash_cut(data: dict) -> tuple[float, str]:
    return max(((v, k) for k, v in dash_sources(data).items()), default=(0, ""))


def num(v: float) -> str:
    s = f"{v:.4g}"
    return s + ("f" if "." in s or "e" in s else ".f")


def fencer(data: dict) -> list[tuple[str, float, str]]:
    """FENCER's numbers from the data; stops when one is missing or not above 0."""
    out = []
    for name, ability, key, *upgraded in FENCER:
        b = data.get(ability)
        if key.startswith("m_"):
            # A field of the ability's VData, not a property.
            p = {"m_strValue": b.get(key)} if isinstance(b, dict) else {}
        else:
            p = ((b.get("m_mapAbilityProperties") or {}).get(key) if isinstance(b, dict) else None) or {}
        # A time may carry its unit ("0.3s").
        v = number(re.sub(r"(?<=\d)s$", "", str(p.get("m_strValue") or "").strip())) if isinstance(p, dict) else None
        if not v or v <= 0:
            raise SystemExit(f"{ability}.{key} is missing or not above 0: check FENCER and the Apollo cue models")
        source = f"{ability} {key}"
        if upgraded and upgraded[0]:
            bonus = 0.0
            for up in b.get("m_vecAbilityUpgrades") or []:
                for pu in (up or {}).get("m_vecPropertyUpgrades") or []:
                    if isinstance(pu, dict) and pu.get("m_strPropertyName") == key:
                        bonus += max(0.0, number(pu.get("m_strBonus")) or 0)
            v += bonus
            source += " with every upgrade"
        out.append((name, v, source))
    return out


def table(rows: list[dict], cut: tuple[float, str], sources: dict[str, float],
          fencer_numbers: list[tuple[str, float, str]]) -> str:
    lines = [
        "// Generated by tools/threats.py from the installed game's VData. Do not edit:",
        "// run the tool again. Included by game/threats.cpp only.",
        "#pragma once",
        "#include \"game/threats.h\"",
        "",
        "namespace gk::game::threats::data {",
        "",
        "// id, token, delivery, flags, delay, channel, range, radius, speed, size, tracking, lock, cone, after, effects, optional prediction and gravity scale",
        "constexpr Threat kThreats[] = {",
    ]
    for r in rows:
        flags = [f for f, on in (("Movement", r["movement"]), ("Channelled", r["channelled"]),
                                 ("Ultimate", r["ultimate"]), ("Through", r["through"]),
                                 ("Ignores", r["ignores"]), ("Item", r["item"]), ("UnitPick", r["unit_pick"]),
                                 ("NoSpellBlock", r["no_spell_block"]), ("Gated", r["gated"]),
                                 ("EndBlast", BLAST.get(r["id"], False) and prediction(r) == "Blast")) if on]
        fl = " | ".join(f"Flag::{f}" for f in flags) or "0"
        ef = " | ".join(f"Effect::{e}" for e in r["effects"]) or "0"
        model = prediction(r)
        suffix = "" if model == "Unsupported" else f", Prediction::{model}"
        if model != "Unsupported" and r["gravity"] > 0:
            suffix += f", {num(r['gravity'])}"
        lines.append(f"    {{\"{r['id']}\", 0x{r['token']:08X}u, Delivery::{r['delivery']}, uint16_t({fl}), "
                     f"{num(r['delay'])}, {num(r['channel'])}, {num(r['range'])}, {num(r['radius'])}, "
                     f"{num(r['speed'])}, {num(r['size'])}, {num(r['tracking'])}, {num(r['lock'])}, "
                     f"{num(r['cone'])}, {num(r['after'])}, uint16_t({ef}){suffix}}},")
    lines += ["};", "",
              "// Maximum ground dash reduction by source across upgrade levels.",
              f"// ({cut[1]}'s, MOVEMENT_GROUND_DASH_REDUCTION_PERCENT).",
              f"constexpr float kMostDashCut = {num(cut[0])};",
              "constexpr struct DashSource { uint32_t token; float cut; bool self; } kDashSources[] = {"]
    for name, value in sorted(sources.items()):
        token = items.murmur2(name.lower().encode())
        self_cast = "true" if name == "upgrade_metal_skin" else "false"
        lines.append(f"    {{0x{token:08X}u, {num(value)}, {self_cast}}}, // {name}")
    lines += ["};", "",
              "// Apollo's numbers the cue models rest on (FENCER): ability, property.",
              "constexpr Fencer kFencer = {"]
    for name, value, source in fencer_numbers:
        lines.append(f"    {num(value)}, // {name}: {source}")
    lines += ["};", "", "} // namespace gk::game::threats::data", ""]
    return "\n".join(lines)


def audit_line(owner: str, name: str, r: dict) -> str:
    """Report model eligibility. Actual timing, local state and preferences still apply."""
    model = prediction(r)
    dash = model in ("Direct", "Blast", "Charged", "ArmedBlast", "Stake", "Charge", "Sticky", "Combustion",
                     "Escape", "Daggers", "Pulse", "Spot")
    guard = model != "Unsupported" and not ((r["through"] or r["ignores"]) and not r["gated"])
    reason = {
        "Direct": "Observed flight along its velocity and gravity",
        "Blast": "Observed flight to its first contact, then the blast there",
        "Charged": "Observed gun bullet with the charged ability's radius",
        "TrackedItem": "Tracked flight toward victim",
        "SelectedLift": "Confirmed victim during cast delay",
        "Pulse": "Pending pulse around caster",
        "Spot": "Pending hit at the cast's ground point",
        "ArmedBlast": "Observed stop, then first blast",
        "Stake": "Traced landing, then tether",
        "Charge": "Live charge, dash only as a bystander",
        "Sticky": "Attached bomb, dash only as a bystander",
        "Combustion": "Active fuse around moving caster",
        "Escape": "Remaining distance from original mark",
        "Venom": "Venom expiry on victim, protection only",
        "Timer": "Timer's expiry on victim, protection only",
        "Daggers": "Paired pending explosion time and position",
        "Cued": "Hit timed from its cue, Counterspell only",
    }.get(model)
    if not reason:
        if r["id"] == "upgrade_phantom_strike":
            reason = "Teleport without verified advance notice"
        elif r["id"] == "upgrade_target_stun":
            reason = "Counterspell only, from the victim's delayed stun timer"
        elif r["id"] == "ability_nano_catform":
            reason = "Cat form and movement speed only"
        elif r["id"] == "ability_frank_revive":
            reason = "Excluded by design. Death triggers a slow and a later revival stun"
        elif r["id"] in ("ability_smoke_bomb", "upgrade_rocket_booster", "upgrade_magic_carpet", "upgrade_warp_stone"):
            reason = "Self only"
        elif r["delivery"] == "None":
            reason = "No direct hostile cast identified"
        elif r["unit_pick"] or r["delivery"] == "Unit":
            reason = "Unverified selection or application time"
        elif r["delivery"] == "LockOn":
            reason = "Individual lock progress unknown"
        elif r["movement"]:
            reason = "Caster movement or landing unresolved"
        elif r["delivery"] == "Ground":
            reason = "Placement unknown"
        elif r["delivery"] in ("Projectile", "Bullet", "Homing"):
            reason = "Flight or impact phase unverified"
        else:
            reason = "No verified shape and timing model"
    return f"| {owner} | {name} | {r['delivery']} | {'Yes' if dash else '-'} | {'Yes' if guard else '-'} | {reason} |"


def build(game: Path, cli: Path, audit: Path | None = None) -> str:
    vpk = game / game_art.VPK
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        for n in ("abilities", "heroes"):
            r = subprocess.run([str(cli), "-i", str(vpk), "-o", str(work / f"{n}.vdata"), "-d", "-f", f"scripts/{n}.vdata_c"],
                               capture_output=True, encoding="utf-8", errors="replace")
            if r.returncode:
                raise SystemExit("Source2Viewer-CLI failed: " + (r.stderr or r.stdout)[-800:])
        abilities_text = (work / "abilities.vdata").read_text(encoding="utf-8-sig")
        heroes_text = (work / "heroes.vdata").read_text(encoding="utf-8-sig")
    hero_names = game_art.tokens(game / game_art.LOC_HEROES)
    ability_names = game_art.tokens(game / game_art.LOC_ABILITIES)
    kit = game_art.build_kit(heroes_text, abilities_text, hero_names, ability_names)
    data = source2.KV3.parse(abilities_text)
    inherited = ((data.get("common_properties") or {}).get("m_mapWeaponInfos") or {}).get("primary")
    if not isinstance(inherited, dict) or set(inherited) != INHERITED_BULLET:
        raise SystemExit("common_properties' bullet record changed: check INHERITED_BULLET")
    check_defaults(game)
    check_channel_timers(data)
    guns = guns_of(heroes_text)
    rows, seen = [], set()
    report = ["# Dodge eligibility", "",
              "Yes means a predictor exists. A response still requires current evidence, clearance or protection, "
              "and an enabled selection. A dash in a cell means unsupported. Delivery is a data hint.", "",
              "| Source | Attack or action | Delivery | Dash | Guard | Evidence or limitation |",
              "|---|---|---|---|---|---|"]
    for h in kit:
        for a in h["abilities"]:
            if a["id"] in seen:
                continue
            seen.add(a["id"])
            b = data.get(a["id"])
            if not isinstance(b, dict):
                raise SystemExit(f"{a['id']}: in the kit but not in abilities.vdata")
            rows.append(row(a, b))
            if a["id"] in CHARGED:
                charged_shot(rows[-1], b, data.get(guns.get(h["code"], "")))
            if audit:
                report.append(audit_line(h["name"], a["name"], rows[-1]))
    if not rows:
        raise SystemExit("no abilities: has the format changed?")
    # Every active item the shop sells that can reach an enemy hero, and the
    # passive ones whose proc leaves a timer on it.
    n_kit = len(rows)
    for i in items.items_of(data, {}, game_art.item_tokens(game) if audit else {}):
        if not (i["sold"] and (i["active"] or i["name"] in game_art.TIMER_PROCS)):
            continue
        r = row({"id": i["name"]}, data[i["name"]])
        if audit and not i["street_brawl"]:
            report.append(audit_line("Item", i["display"] or i["name"], r))
        if r["delivery"] != "None":
            rows.append(r)
    if len(rows) == n_kit:
        raise SystemExit("no active item reaches an enemy hero: has the format changed?")
    cut = dash_cut(data)
    if cut[0] <= 0:
        raise SystemExit("nothing cuts a ground dash: has the format changed?")
    if audit:
        audit.parent.mkdir(parents=True, exist_ok=True)
        audit.write_text("\n".join(report) + "\n", encoding="utf-8")
    return table(rows, cut, dash_sources(data), fencer(data))


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--game", default=None, help="the Deadlock folder (default: found through Steam)")
    ap.add_argument("--cli", default=None, help="Source2Viewer-CLI.exe (default: tools/source2.py's)")
    ap.add_argument("--check", action="store_true", help="only say whether the table matches the installed game")
    ap.add_argument("--audit", type=Path, help="write a Markdown eligibility table for hero kits and shop actives")
    a = ap.parse_args()
    text = build(source2.game_arg(a.game), Path(a.cli) if a.cli else source2.default_cli(), a.audit)
    n = text.count("\n    {")
    if a.check:
        current = TABLE.read_text(encoding="utf-8") if TABLE.is_file() else ""
        if current != text:
            print(f"FAIL threats: {TABLE.relative_to(ROOT)} differs from the installed game; run tools/threats.py")
            return 1
        print(f"PASS threats: {n} abilities, as in the installed game")
        return 0
    TABLE.write_text(text, encoding="utf-8", newline="\n")
    print(f"{n} abilities -> {TABLE.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
