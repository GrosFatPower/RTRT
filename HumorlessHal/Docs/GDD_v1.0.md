# HUMORLESS HAL — Game Design Document (GDD v1.0)

**Status:** Locked Specification Baseline (supersedes `Humorless_Hal_GDD_v0.1.pdf`)  
**Target Release:** Commercial Standalone Release on **itch.io** (Public Vertical-Slice Demo → Full v1.0 Episode + Endless Survival)  
**Platforms:** Windows x64 (Primary, Vulkan 1.3) & macOS Apple Silicon (Secondary, Metal 3.2+)  
**Companion Documents:** `TDD_v1.0.md` (Technical & RTRT Engine Architecture) • `ROADMAP_AND_PRODUCTION.md` (Milestones, Asset Pipeline, QA & Shipping)

---

## 1. Vision, High Concept & Tone

### 1.1 High Concept
**Humorless Hal** is a fast-paced, single-player "modern-retro" horde arena FPS built as a loving tribute to Croteam's *Serious Sam: The First Encounter*. The player steps into the combat boots of **Hal**, an unflappable, deadpan field operative dropped into sun-drenched monumental desert ruins overrun by an extradimensional alien-mythological legion. Armed with an oversized arsenal that never stops to reload magazines, Hal survives through relentless movement, full-speed backpedaling, spatial awareness, target prioritization, and crowd-shredding firepower against **100 to 250+ simultaneous enemies**.

> **Design Promise:** *Easy to learn. Difficult to master.* Immediate arcade control, crystalline threat silhouettes in vast sunlit arenas, thunderous weapons, and triumphant flow-state mastery against overwhelming odds.

### 1.2 Tone & Protagonist Identity ("Hal")
- **Earnest Action + Deadpan Stoicism:** Despite the ironic title, *Humorless Hal* is **not** a slapstick parody or fourth-wall comedy. The world, monster threat, and combat spectacle are presented earnestly, energetically, and larger-than-life.
- **Hal's Characterization:** Where classic 90s/2000s action heroes crack wisecracks, Hal possesses **zero sense of humor**. Facing two hundred charging minotaurs and screaming bomb-runners out of an ancient-alien obelisk, Hal treats apocalyptic carnage with literal, stoic, bureaucratic professionalism.
- **Voice & Narrative Presence:**
  - Sparing, ultra-dry deadpan voice callouts triggered only at high-impact beats (picking up a new heavy weapon, clearing a massive arena lock-in, discovering an absurdly hidden secret, or toppling a boss), paired with optional subtitles and a voice-frequency/mute toggle.
  - **Zero Unskippable Cutscenes:** Action is never interrupted by camera-stealing cinematics. All lore, tactical briefings, monster anatomy notes, and dry field reports live inside Hal's toggleable **H.A.L.-TAC Field Dossier** (an homage to *Serious Sam*'s tactical computer) and brief illustrated level splash/tally cards.

### 1.3 Tribute vs. Original IP Boundaries (Copyright & Trademark Safety)
Because *Humorless Hal* will be published publicly on **itch.io**, it must remain **100% original intellectual property** — an affectionate mechanical tribute to classic horde shooters, never a clone or derivative of copyrighted material:
- **Mechanics Are Inspiration; Expression Is 100% Original:** Fast backward-kiting combat, multi-wave courtyard lock-ins, overcharge pickups, and audio-telegraphed explosive runners are uncopyrightable genre mechanics. Every character name, monster design, silhouette, logo, UI emblem, sound effect, voice line, and musical melody in *Humorless Hal* must be completely original.
- **Explicit Prohibitions:** Never reference or imitate Croteam trademarked names (*Serious Sam*, *Mental*, *NETRICSA*, *Sirian Werebull*, *Kleer*, *Beheaded Kamikaze*), iconic copyrighted emblems (the *Serious* bomb logo), Sam Stone's exact attire/catchphrases, or audio impressions of copyrighted monster screams.

---

## 2. Core Design Pillars

| Pillar | Player-Facing Experience | Non-Negotiable Design Rules |
|---|---|---|
| **1. Relentless Momentum** | Never stop moving, aiming, and firing. | Full-speed backpedaling & strafing, zero stamina bar, zero cover mechanics, zero fall damage, and **zero magazine reload (`R`) interruptions**. |
| **2. Readable Horde Pressure** | Overwhelming numbers that form a solvable 3D puzzle rather than chaotic visual noise. | Difficulty comes from **enemy role combinations, approach angles, and projectile patterns** — never spongy bullet-sink HP inflation. Every enemy silhouette, wind-up, and audio cue is unmistakable at 50 meters. |
| **3. Thunderous, Distinct Arsenal** | Every weapon solves a specific crowd geometry problem and feels immediately impactful. | 6 distinct weapons feeding directly from 5 clear ammo pools; each has unique range, area-of-effect, knockback, and audio-visual signature. |
| **4. Monumental Open Arenas** | Vast, sunlit spaces built for kiting, circle-strafing, vertical leaps, and route planning. | Wide courtyards, tiered terraces, obelisk sightline breakers, and subterranean chambers — avoiding cramped corridor-shooter bottlenecks. |
| **5. Pure Old-School Skill Loop** | Direct arcade mastery with modern visual polish and quality-of-life. | No crafting, skill trees, weapon attachment menus, or regenerating health. Secrets, overcharge shards, par times, and arcade scores reward mastery. |

---

## 3. Product Content Scope (Prototype → Demo → itch.io v1.0)

To ensure the project grows cleanly from a proven engine and gameplay core into a complete commercial itch.io release without wasted art effort, content is gated across four stages — starting with **100% placeholder Greybox Test Maps** before any production environment or character art is introduced:

| Feature / Content | Stage 1: Greybox Gameplay Validation | Stage 2: Public itch.io Demo | Stage 3: itch.io v1.0 Release |
|---|---|---|---|
| **Playable Maps** | **3 Pure Greybox Validation Maps** (*Movement Gym*, *Firing Range*, *Arena Crucible*) | **Level 1** (*The Sunlit Colonnade*) | **4 Interconnected Episode Levels** + Final Boss Sanctum |
| **Visuals & Audio** | Procedural metric 1m-grid blocks, color-coded enemy proxies, procedural synth SFX | Production Sandstone `.glb` kit, stylized PBR enemies/weapons, recorded SFX/Music | Full 4-biome PBR kits, VFX polish, Hal deadpan voice lines, Path-Traced Photo Mode |
| **Endless Survival Mode** | Wave Director Stress Harness (`100–250+` proxies) | **1 Survival Arena** + Local High Scores | **3 Themed Survival Arenas** + Medal Tiers & Score Tallies |
| **Weapons** | 2 → 6 (validated first as geometric proxies) | 4 (Pistol, Coach Shotgun, Minigun, Rocket Launcher) | **All 6 Weapons** (+ Dual Pistol upgrade, Grenade Launcher, Laser Repeater) |
| **Enemy Roster** | 2 → 5 (color-coded geometric capsules/rigs) | 4 (Swarmer, Caster, Bomb-Runner, Minotaur Brute) | **5 Horde Archetypes + 1 Multi-Phase Sanctum Titan Boss** |
| **Narrative / UX** | Minimal functional combat HUD + Debug Telemetry | Commercial Vector Menus/HUD + H.A.L.-TAC Dossier | Full EN + FR Localization, 4 Difficulties, Accessibility |

---

## 3A. Greybox Gameplay Validation Suite (Pre-Production Mandate)

**Core Design Rule:** *If combat is not exhilarating with colored boxes on a checkered floor, high-resolution textures will not save it.* Before building any production temple level or importing final monster art, every movement, weapon, AI, and wave-pacing parameter must be tuned and signed off inside three dedicated **Greybox Maps** constructed entirely with RTRT's procedural metric blockout primitives:

### 3A.1 Greybox Visual Readability Grammar
- **World-Space `1.0 m` Metric Grid Material:** Neutral mid-grey (`#7A7E85`) walls and (`#545860`) floors with crisp `1 m` and `5 m` measurement lines so jump distances, splash radii, and sightlines are readable by eye.
- **Functional Color Coding:**
  - *Traversable Stairs / Ramps / Jump-Down Ledges:* Warm Amber (`#D98A2B`).
  - *Sliding Arena Gates & Triggers:* Cyan (`#2BC4D9`).
  - *Breakable Secret Walls & Pickups:* Emerald Green / Gold.
  - *Enemy Silhouettes:* Unmistakable high-contrast solid proxy colors matching their final role — **Ivory** (Jackal Swarmer), **Neon Green** (Solar Caster), **Blazing Red-Orange** (Overload Zealot), **Deep Bronze-Crimson** (Minotaur Brute), **Violet** (Flying Gargoyle).

### 3A.2 The Three Mandatory Greybox Maps
1. **`Greybox_01_MovementGym` — Locomotion, Stairs & Rocket-Jump Course**
   - Standardized test stations: step-height ladder (`0.15 m` → `0.55 m`) tested while backpedaling blind; slope ramps (`15°`, `30°`, `45°`, `50°` slide wall); multi-tier `12 m` drop platforms validating zero-fall-damage air control; `1.1 m` crouch vents; vertical meter wall for rocket-jump height calibration; and a timed figure-8 pill/shard kiting track.
2. **`Greybox_02_FiringRange` — Arsenal, Ballistics, Splash & Gib Lab**
   - Distance-marked shooting lanes (`5 m`, `15 m`, `30 m`, `60 m`) with Armored (`66%` absorption) and Unarmored target dummies displaying live floating DPS/stagger/overkill-gib readouts; angled bank-shot walls for the Bounce Grenade Launcher; and infinite ammo/health reset pedestals.
3. **`Greybox_03_ArenaCrucible` — Full 200-Enemy Horde Loop Validation (`120 m x 120 m`)**
   - Full-scale geometric arena reproducing Serious Sam's core spatial grammar using pure primitives: wide open center court, 12 colonnade sightline-breaking pillars, a central stepped obelisk plinth, two elevated side terraces connected by wide stairs and jump-off ledges, 4 perimeter spawn alcoves with sliding cyan gates, perimeter ammo depots, and 1 deadpan "bait `+2 HP` pill" trap pedestal in a side alcove.
   - **Go/No-Go Production Gate:** Must deliver an addictive, repeatable 3-wave 150–200+ enemy encounter at ≥ 60 FPS using **only** greybox geometry and procedural audio before Level 1 art assembly begins.

---

## 4. Setting, World & Episode Progression

### 4.1 Aesthetic & World Premise
Deep in an uncharted desert basin, an archaeological excavation has awakened a dormant **Ancient-Alien Megastructure** buried beneath monumental sandstone temples. Extradimensional portals embedded within pharaonic obelisks are pouring biological-arcane war beasts onto Earth. Hal is dispatched alone to shut down the primary Pyramid Conduit.

### 4.2 Four-Level Episode Arc (+ Survival Arenas)
Each campaign level targets **12–20 minutes** of first-playthrough action (totaling ~60–80 minutes for a first Episode run, plus high-replayability score/secret hunting and Endless Survival Mode):

1. **Level 1 — *The Sunlit Colonnade* (Exterior Desert Ruins & Obelisk Courtyards)**
   - *Mood & Palette:* Blazing blue sky (`SkyAtmosphere`), golden sandstone colonnades, sunken courts, long sightlines.
   - *Gameplay Focus:* Introduces fast movement, Heavy Pistol → Dual Pistols, Coach Shotgun, Rocket Launcher; escalates from 20-enemy skirmishes to a 120-enemy Great Courtyard finale.
2. **Level 2 — *Oasis of the Sunken Gods* (Tiered Aqueducts, Palm Plazas & Cliffside Shrines)**
   - *Mood & Palette:* Turquoise water basins, multi-elevation terraces, jump-off ledges (teaching zero-fall-damage vertical kiting), shadowed porticoes.
   - *Gameplay Focus:* Introduces Rotary Minigun, Bounce Grenade Launcher, and Flying Harpies alongside Bomb-Runner flanks from cliff alcoves.
3. **Level 3 — *Catacombs of the Star-Priests* (Subterranean Torchlit Halls & Alien Conduit Vaults)**
   - *Mood & Palette:* High-contrast warm torch/brazier glow meeting cold cyan ancient-alien emissive crystal architecture; vast underground hypostyle halls (wide pillar spacing, never claustrophobic corridors).
   - *Gameplay Focus:* Introduces Ancient-Alien Plasma/Laser Cannon; high-density multi-directional Minotaur + Swarmer + Caster pressure (150–200+ enemies).
4. **Level 4 — *The Great Pyramid Sanctum* (Monumental Causeway & Titan Boss Arena)**
   - *Mood & Palette:* Sunset/dusk desert causeway leading to a colossal open-air pyramid plaza crowned by an active portal beam.
   - *Gameplay Focus:* Full-arsenal 200+ horde gauntlet up the Grand Causeway, culminating in the multi-phase **Sanctum Titan** boss encounter + horde waves.

### 4.3 Endless Survival Mode
- Unlocks standalone play on **3 dedicated circular/tiered arenas** derived from the Episode's three visual biomes (*Sandstone Arena*, *Oasis Amphitheater*, *Sanctum Core*).
- Escalating procedural Wave Director with Bronze / Silver / Gold / **"Humorless"** time & score medals, persistent local leaderboard, and instant one-button retry.

---

## 5. Player Movement, Camera & Survival Economy

### 5.1 Arcade Movement Model
Humorless Hal uses a **purpose-tuned Serious Sam movement model** built on Jolt `CharacterVirtual` geometry collision (so stairs, ramps, slopes, and ledges never snag) driven by custom arcade velocity curves:

| Parameter | Baseline Tuning Target | Gameplay Rationale |
|---|---|---|
| **Max Ground Speed (All Directions)** | `10.5 m/s` | **100% speed while backpedaling and strafing** — essential for firing backward into advancing hordes. |
| **Ground Acceleration / Deceleration** | `85 m/s²` / `75 m/s²` | Reaches full speed in ~0.12 s and stops crisply without icy sliding. |
| **Sprint** | **None (Always Fast)** | Eliminates finger fatigue and ensures firing never drops movement speed. (Optional "Walk" modifier key for precision ledge peeking). |
| **Jump Vertical Speed & Gravity** | `7.8 m/s` impulse / `22.0 m/s²` gravity | Snappy, responsive arc (~1.38 m apex) clearing low ruins, shockwaves, and swarmers. |
| **Air Control** | `65%` directional authority | Strong mid-air trajectory adjustment to dodge projectiles while airborne without requiring esoteric strafe-jump exploits. |
| **Stair Step-Up & Max Walkable Slope** | `0.45 m` step / `46°` slope | Effortless backward kiting up temple stairs and rubble without catching heels. |
| **Crouch** | Instant height drop (`1.80 m` → `1.05 m`) at `5.5 m/s` | Used strictly for secret vents/alcoves and ducking under specific horizontal beams; no crouch-slide complexity. |
| **Fall Damage** | **0 (Disabled)** | Encourages bold leaps from upper temple tiers directly into lower courtyards. |
| **Explosion Self-Knockback (Rocket Jump)** | Enabled (`1.35x` player impulse, `35%` self-damage) | Rewards advanced players reaching elevated secrets or escaping corner traps at a fair health/armor cost. |

### 5.2 Health, Armor & Overcharge Economy
- **No Automatic Health Regeneration.** Every point of survival is earned in the arena.
- **Dual Resource Pools with Classic Overcharge:**
  - **Standard Maximum:** `100 Health` / `100 Armor`.
  - **Overcharge Maximum:** `200 Health` / `200 Armor` (achievable only via small overcharge shards/pills and Secret Mega-Relics; values >100 **do not decay** over time, rewarding thorough secret hunting!).
- **Flat 66% Armor Absorption Rule:**
  - Whenever `Armor > 0`, incoming damage `D` splits into `ArmorDamage = ceil(D * 0.66)` and `HealthDamage = D - min(Armor, ArmorDamage)`.
  - Simple, transparent, and immediately readable on the HUD without requiring players to memorize color-coded absorption percentages.
- **Pickup Catalogue:**
  - *Breadcrumb Overcharge Pickups (ignore 100 cap, up to 200):* **Vitality Pill (`+2 HP`)**, **Scarab Armor Shard (`+2 Armor`)** — placed in lines along kiting routes and secret paths.
  - *Standard Sustain Pickups (capped at 100):* **Field Stim (`+15 HP`)**, **Medkit (`+35 HP`)**, **Large Field Kit (`+75 HP`)**, **Light Vest (`+25 Armor`)**, **Heavy Plate (`+50 Armor`)**, ** Pharaonic Aegis (`+100 Armor`)**.
  - *Secret / Climax Relics (cap at 200):* **Ankh Heart (`+100 HP` up to 200)**, **Titan Carapace (`+100 Armor` up to 200)**.
  - *Arena Restock & Heavy Drops:* Major arenas feature perimeter ammo/health depots (with optional wave-triggered restock pedestals lighting up mid-battle) plus small `+5 HP / Ammo` bonus shards dropped by Charging Minotaurs to reward aggressive close-quarters kills.

---

## 6. Arsenal & Combat Mechanics

### 6.1 Universal Weapon Rules
1. **Direct Reserve Ammo (Zero Magazine Reloads):** Pressing fire draws straight from the weapon's shared ammo pool. Combat rhythm is governed purely by fire cadence, projectile travel, and weapon switching — never an `R` reload animation.
2. **Instant-Responsive Weapon Switching:** `0.18 s` holster/draw swap time so players can combo-switch (e.g., Rocket a swarm → instant swap to Heavy Pistol/Minigun to snipe a Bomb-Runner at point-blank range).
3. **5 Shared Ammo Pools:**
   - *Standard Rounds:* Infinite (Pistols).
   - *Buckshot Shells* (Max `100`) — Coach Shotgun.
   - *7.62mm Minigun Belt* (Max `500`) — Rotary Minigun.
   - *High-Explosive Ordnance* (Max `50`) — Shared or split cleanly into *Rockets* (Max `50`) & *Grenades* (Max `50`) -> **5 total finite pools: Shells (100), Bullets (500), Rockets (50), Grenades (50), Energy Cells (400)**.

### 6.2 Complete v1.0 Weapon Roster

| Slot | Weapon | Ammo Pool | Delivery Type | Fire Cadence | Base Damage | Tactical Role & Feel |
|---|---|---|---|---|---|---|
| `1` | **Heavy Service Pistol** *(Upgrades to **Dual Heavy Pistols**)* | Infinite | Hitscan | `3.5 /s` (`7.0 /s` Dual) | `22` per shot | Zero-spread pinpoint finisher; picks off distant Casters and close Bomb-Runners safely without self-splash; reliable fallback. |
| `2` | **Double-Barrel Coach Shotgun** | Shells (`2` per blast, max `100`) | Multi-Pellet Hitscan (`14` pellets, wide horizontal fan) | `1.15 /s` (punchy break-action cycle) | `14 x 13` (`182` point-blank) | Devastating close-quarters deleter & stagger tool; evaporates 2–3 charging Swarmers at once or chunks a Minotaur mid-charge. |
| `3` | **M-600 Rotary Minigun** | Bullets (max `500`) | Rapid Hitscan (`1.2°` tight cone) | `0.22 s` spin-up → `18 /s` | `16` per round (`288 DPS`) | Sustained crowd lawnmower and anti-air shredder; audible barrel whine and brass/tracer storm. |
| `4` | **Goliath Rocket Launcher** | Rockets (max `50`) | Linear Projectile (`38 m/s`) + Splash (`5.5 m` radius) | `1.25 /s` | `120` direct + `100` splash (linear falloff) | Primary long/mid-range horde clear and knockback tool; gibs clustered Swarmers/Casters on direct impact. |
| `5` | **Jackal Bounce Grenade Launcher** | Grenades (max `50`) | Arcing Ballistic Projectile (`26 m/s`–`42 m/s` optional charge) | `1.6 /s` | `150` splash (`6.2 m` radius) | Indirect-fire powerhouse: bounces off walls/steps to clear alcoves, crests, and pursuing packs; detonates immediately on direct enemy contact or after `2.2 s`. |
| `6` | **Star-Priest Laser Repeater** | Energy Cells (max `400`) | Fast Plasma Bolts (`75 m/s`, quad-barrel cycle, pierces `1` light target) | `10 /s` | `32` per bolt (`320 DPS`) | Late-game high-velocity precision heavy DPS against Minotaurs, Flyers, and the Sanctum Titan Boss. |

### 6.3 Damage Types, Hit Reactions & Gibbing
- **Damage Categories:** `Bullet`, `Buckshot`, `Explosive`, `Energy`, `Melee`.
- **Stagger / Flinch Thresholds:** Enemies accumulate stagger impulse; high single-frame bursts (Coach Shotgun blast, Rocket splash) trigger a brief `0.35 s` `Stunned` flinch that interrupts ranged wind-ups or charges (with diminishing cooldown on Heavies/Bosses so they cannot be permastunned).
- **Overkill Arcade Gibbing:** If killing damage drops an enemy below `-35%` of its Max HP (or any lethal `Explosive` hit on light/medium enemies), the enemy shatters immediately into stylized bouncing gore/stone/armor chunks (`3.5 s` lifetime, fade/sink out) with a punchy pop — clearing sightlines instantly and delivering unmistakable explosive satisfaction.

---

## 7. Enemy Roster, AI Roles & Final Boss

### 7.1 Horde Design Philosophy ("The Chessboard at 60 MPH")
Every enemy in *Humorless Hal* has **zero hitscan attacks**. All ranged enemy attacks are **visible, dodgeable 3D projectiles** with distinct colors, speeds, and audio cues so a skilled player in motion can read and evade fire from 100+ monsters simultaneously.

### 7.2 Complete v1.0 Enemy Catalogue

| # | Archetype | Working Name & Silhouette | HP | Move Speed | Behavior & Attack Pattern | Audio / Visual Telegraph | Tactical Question Asked |
|---|---|---|---|---|---|---|---|
| **1** | **Fast Melee Swarmer** *(M1 Prototype)* | **Anubis Jackal-Fiend** — Lean, hunched bone-plated quadruped/biped leaper | `55` | `11.5 m/s` | Sprints along flow-field in packs of 8–30; performs a short `4 m` lunge slash (`18 dmg`) when in range. | Clattering bone hooves + metallic hiss before lunge. | *"Keep moving backward and clear packs before they surround your ankles."* |
| **2** | **Ranged Projectile Caster** *(M1 Prototype)* | **Solar Cultist / Bio-Acolyte** — Tall robed/armored priest with glowing emerald staff | `90` | `5.5 m/s` | Advances to `18–35 m` preferred ring, stops, raises glowing staff (`0.65 s` wind-up), fires 1–3 emerald plasma orbs (`22 m/s`, `20 dmg`), sidesteps. | Bright green charge flare above head + rising synth chime. | *"Never run in a straight line; strafe-weave or pick off backline artillery."* |
| **3** | **Suicidal Bomb-Runner** *(Demo & v1.0)* | **Overload Zealot** — Headless/visorless sprinting cyber-mummy carrying twin glowing solar cores | `45` | `14.0 m/s` | Sprints directly at Hal faster than player max speed; detonates at `2.4 m` (`55 dmg` to player) — **AND shooting it triggers an instant `4.5 m` chain-explosion (`90 dmg` to nearby enemies!)**. | Continuous, unmistakable rising doppler scream/siren audible over all combat noise. | *"Drop everything, snap-aim by ear, and turn a lethal threat into a free crowd-clearing bomb!"* |
| **4** | **Heavy Charging Brute** *(M1 Optional / Demo & v1.0)* | **Bronze Minotaur** *(Poster Icon)* — Towering horned bull-titan with glowing magma chest | `480` | `7.5 m/s` (`17.0 m/s` charge) | Pursues steadily; at `12–28 m` clear LOS, paws ground (`0.8 s` roar telegraph) and locks into a commit-line bull charge (`45 dmg` + heavy knockback), Recover-pausing `1.1 s` if dodged or slammed into a pillar. | Deep brass horn roar + dust trail; exposed glowing back/chest core during recovery. | *"Bullfight-sidestep the charge at the last moment, then punish with Coach Shotgun or Laser."* |
| **5** | **Aerial Harasser** *(v1.0)* | **Winged Sand-Gargoyle** — Wide dark wingspan silhouetted against bright desert sky | `80` | `9.5 m/s` (air) | Circles at `8–18 m` altitude ignoring ground flow-field obstacles; swoops slightly to spit 2 amber firebolts (`26 m/s`, `15 dmg`). | Piercing screech + crisp dark wing silhouette against sky. | *"Break tunnel vision on the floor — look up and sweep the sky with the Minigun or Pistol."* |

### 7.3 Episode Final Boss — **The Sanctum Titan (Khnum-Omega)**
- **Scale & Arena:** `14 m` tall ancient-alien biomechanical colossus dominating the Level 4 Great Pyramid Plaza (`120 m x 120 m` open court with 4 destructible/occluding obelisks and perimeter jump-ramps).
- **HP & Three-Phase Escalation (`12,000 HP` on Normal):**
  - **Phase 1 (100% → 65% HP):** Sweeping twin solar-orb barrages + ground-slam shockwave rings (must be jumped over!) + light Jackal/Bomb-Runner waves providing ammo drops.
  - **Phase 2 (65% → 30% HP):** Shoulder obelisk-pylons open (`1.5x` weak-point multiplier), firing slow homing plasma meteors (shootable mid-air!) while Minotaur squads enter from side gates.
  - **Phase 3 (30% → 0% HP):** Chest portal core exposed (`2.0x` weak-point), rapid shockwave combos + continuous 150-enemy desperation horde until final core overload explosion.

---

## 8. Encounter Design, Secrets & H.A.L.-TAC Codex

### 8.1 Encounter Pacing & Wave Overlap Rule
- **Exploration → Lock-In → Escalation → Catharsis:**
  - Quiet architectural traversal (30–90 seconds) builds anticipation, offers panoramic vistas of the next courtyard, and hides secrets.
  - **Arena Triggers:** Entering a courtyard threshold, pulling an obelisk lever, or picking up a conspicuously isolated `+2 HP` pill / new weapon pedestal locks stone gates with a heavy rumble and slams immediately into high-BPM War Music.
  - **Zero-Lull Wave Overlap:** Multi-wave encounters trigger Wave `N+1` automatically as soon as **≤ 25% of Wave `N` remains alive** (or a backup max timer elapses), keeping horde pressure continuous until the final climax wave clears and victory chimes sound.

### 8.2 Secrets & Deadpan Gags
- Every Episode level contains **5 to 8 hand-crafted Secrets** tracked on the HUD/Tally (`Secrets Found: X / Y`):
  - Cracked sandstone walls destructible via Rocket/Grenade splash.
  - Vertical rocket-jump or ledge-parkour terraces atop colonnades.
  - Cheeky "Bait Secrets" (e.g., picking up a tiny `+2` Scarab Shard in a dead-end alcove spawns 12 screaming Overload Zealots — alongside a hidden Rocket crate to blow them all up in one shot!).

### 8.3 H.A.L.-TAC Field Dossier (`Tab` Key)
- Instant zero-load tactical overlay with 4 clean tabs:
  1. **Mission Brief:** Current objective, live kill/secret counters, dry HQ dispatch log.
  2. **Threat Bestiary:** Unlocks automatically upon first sighting each monster archetype (3D portrait/icon, exact HP, attack notes, Hal's literal tactical assessment).
  3. **Ordnance Specs:** Weapon stats, ammo pool status, and tactical usage tips.
  4. **Field Logs:** Environmental tablets scanned in ruins detailing the ancient-alien excavation collapse.

---

## 9. HUD, Menus, Difficulty & Accessibility

### 9.1 HUD Layout (Custom Vector Overlay — Zero Raw Dev Windows)
- **Bottom-Left:** Bold, high-contrast **Health** (`+100`, flashes red ≤ 25, cyan/gold tint when Overcharged > 100) and **Armor** (`50`, gold/cyan overcharge).
- **Bottom-Right:** Active Weapon silhouette icon + large **Reserve Ammo Counter** + compact 5-pool ammo strip showing reserve bars for all weapons at a glance.
- **Top-Center (Contextual Only):** Boss HP bar during Sanctum Titan fight; subtle `2.0 s` toast notification on *"Secret Discovered (3/7)"*, *"Checkpoint Reached"*, or *"New H.A.L.-TAC Entry — press [Tab]"*.
- **Center Reticle:** Clean customizable crosshair (dot/cross/circle, color, opacity) + crisp `0.08 s` hit-confirm tick (distinct pitch/flash on lethal kill) + directional red edge damage chevron indicating off-screen attacker angle.

### 9.2 Four Difficulty Tiers
Difficulty scales **spawn budgets, projectile speed, incoming damage, and pickup generosity** rather than turning basic monsters into tedious bullet sponges:

| Tier | Horde Count Multiplier | Enemy Projectile Speed | Incoming Damage to Hal | Pickup Yield | Intended Player |
|---|---|---|---|---|---|
| **1. Tourist** | `0.65x` | `0.80x` | `0.50x` | `1.50x` (+ extra arena restock) | Casual / sightseer / relaxed power-fantasy run |
| **2. Normal** | `1.00x` (100–160 peak) | `1.00x` | `1.00x` | `1.00x` | Standard balanced arcade first playthrough |
| **3. Hard** | `1.25x` (140–200 peak) | `1.15x` | `1.25x` | `1.00x` | Veteran FPS players demanding tight kiting & target priority |
| **4. Humorless** | `1.50x` (180–250+ peak) | `1.25x` | `1.60x` | `1.25x` Ammo / `0.85x` HP | True *Serious* challenge: maximum horde chaos with extra ammo to match |

### 9.3 Controls, Accessibility & Localization
- **Localization:** Full **English (EN)** and **French (FR)** localization from day one of UI authoring (menus, HUD notifications, H.A.L.-TAC Dossier, subtitles, tutorial prompts, itch.io store copy).
- **Input Support:** Full rebindable Mouse + Keyboard (`RawMouseMotion` when supported) AND XInput/DualSense Gamepad (`Framework::GamepadInput`) with tunable stick deadzones, response curve, quick weapon wheel/bumper cycle, and optional subtle gamepad magnetism (`0%–100%` slider, off by default on KBM).
- **Comfort & Readability Options:**
  - Horizontal/Vertical **FOV slider (`75°–115°`, default `95°`)**.
  - Independent sliders (`0%–100%`) for **Camera Shake**, **View-Weapon Bob/Sway**, and **Screen Damage Flash**.
  - High-contrast **Enemy Projectile Outline/Glow Boost** toggle and Subtitle size options.
  - Built-in **Zero-Reload Path-Traced Photo Mode** (`F9` or Pause Menu → Photo Mode): freezes 200-monster combat mid-explosion, allows free orbit camera, depth-of-field/exposure tuning, and renders a denoised path-traced PNG screenshot via RTRT's `PathTracerPipeline` + Intel OIDN 2.5.

---

## 10. Visual & Audio Direction

### 10.1 "Modern-Retro" Visual Identity
- **Low/Mid-Poly Silhouettes + High-End PBR & Lighting:** Clean, bold geometry (`1.5k–4k` triangles per horde monster; crisp modular sandstone masonry) illuminated by RTRT's modern **Vulkan 1.3 / Metal Deferred PBR Pipeline**, physically based `SkyAtmosphere`, sharp shadows, emissive plasma projectiles, and optional **Hybrid Ray-Traced Shadows/GI + NVIDIA DLSS**.
- **Color Separation Rule:**
  - *Environment:* Warm sand/ochre, weathered limestone, deep sky blue, turquoise oasis water, dark basalt catacomb stone.
  - *Enemies & Projectiles:* Saturated high-contrast accents — crimson/bronze Minotaurs, stark ivory/obsidian Jackals, neon-emerald Caster orbs, blazing orange/cyan Overload Zealot cores — ensuring threats pop instantly against sandstone walls.

### 10.2 Dynamic Audio & Music Architecture
- **Serious-Style Peace / War Interactive Music:**
  - *Peace Layer:* Atmospheric Middle-Eastern / synth-ambient exploration track.
  - *War Layer:* Driving, high-BPM industrial-metal + tribal percussion track triggered seamlessly the instant an arena gate locks, escalating to a *Climax Layer* during final waves, and resolving with a crisp *Victory Sting* when the last enemy drops.
- **Readable 200-Enemy Soundscape:** Strict voice priority hierarchy ensures Hal's weapons, incoming projectile whooshes, Minotaur charge horns, and **Overload Zealot doppler screams** always cut cleanly through 200 active monsters without audio clipping or mud.
