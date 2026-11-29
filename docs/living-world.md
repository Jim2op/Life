# Living world requirements (game feel, NPC reactions, reactive city)

> **Status: adopted as a project requirement on 2026-11-29**, from the user's "Game Feel & Living World Spec" (same date), corrected to fit the master plan and `CLAUDE.md`. It applies to **every phase** from 2 on: each phase sub-plan (02 networking, 03 world, 04 vehicles, 05 gameplay, 06 progression, 07 launch) must include the parts listed for it in §9, and its milestones must use the street tests (§9.1) as done-when checks.
>
> Order of authority: `docs/master-plan.md` wins over this file, and this file wins over phase sub-plans on NPC and world behaviour. Where this file asks for more than the master plan allows (budgets, lethality), it's flagged in **§10, conflicts the user must settle**, and the master plan stays as it is until the user decides.
>
> **Nothing here starts work.** Each L-milestone is built inside a phase sub-plan, which is written and approved before that phase starts (`CLAUDE.md`).

---

## Changes from the original spec

| # | Original spec | This document | Why |
|---|---|---|---|
| 1 | Written for one player ("the player", "the protagonist") | **Online, about 20 players per server (design range 16–24).** Every rule applies to *each* player. NPC memory, opinion and reputation are keyed by player id, and NPCs weigh all nearby players, not one hero | Master plan §1: an online open-world social physics sandbox (cops vs robbers is one activity) |
| 2 | NPC brains run wherever | NPC decisions that affect gameplay (witnesses, descriptions, reports, shop refusals, reputation, fights, anything that touches the economy or wanted level) run **on the server**, authoritatively. Clients run only the **visual layer**: animation, look-at, facial expressions, barks, phone-filming props, ragdoll detail | `CLAUDE.md`: never trust the client. Master plan §3.6 and sub-plan 01 M7c's network rule: ragdoll motion is visual only |
| 3 | AI code anywhere | Brain, events, groups, memory and reputation live in **`gameplay/`** (or a new `engine/ai` module) and build for the **headless server** with no render/audio/UI dependency | `CLAUDE.md` headless rule |
| 4 | "Police investigate using witness descriptions" | **NPC police** follow golden rule 3. **Player cops** see what the master plan's heat system gives them (bounty, map pings by heat). Witness descriptions **feed that heat system**: no witness means no description and fewer or vaguer pings | Master plan §1: cops "see robbers with bounties"; pings grow with heat. Both must come from the same facts |
| 5 | AI ≤ 3 ms "on the RTX 4060 target" | Budgets are CPU budgets on the **minimum-spec CPU** (master plan §3.1). Client: AI stays inside the **1.0 ms critical-path** line of master plan §3.2 (work spread over job workers may total more). Server: AI shares the "20 players at 30 Hz under 50% of 4 vCPU" budget. The spec's 3 ms is a **proposal** (§10, C1) | Master plan budgets win; the RTX 4060 is a GPU and the dev machine, not the target |
| 6 | Hero tier updates "every frame", full active ragdoll | On the server, "every frame" means **every 30 Hz tick**. Full active ragdoll + behaviours stays capped by sub-plan 01 M7c (default 8 simultaneous near the camera, per client) | Master plan §3.1 server tick; M7c LOD cap |
| 7 | Runs people over, ambulances, blood, a dead shopkeeper | The master plan leans **non-lethal** (knockdown → downed state → arrest/respawn). This document uses **injured/downed** as the default outcome. Whether NPCs can die, and how graphic it is, is **§10, C2** | Master plan §1 main systems, "On-foot" row |
| 8 | "Tell the player through the world, not UI" | Kept for **consequences**. Gameplay-critical information (team, bounty, map pings, arrest state) stays clear in the UI | Master plan pillar 3: "readable play" |
| 9 | Named games and their features in pillars, interactions and §7 ("GTA, not a simulator"; "like Red Dead Redemption 2's greet/antagonize") | Game names are removed from requirements. §8 keeps only the **published techniques** we use (utility AI with advertising smart objects, crowd tiers and time-slicing, AI LOD planned from day one), credited to their public talks. No design, names, dialogue, animations or content are copied | `CLAUDE.md`: original IP only |
| 10 | NPC "personality, role" | Personality is **gameplay data**, not character DNA: an NPC profile (traits, routine, relationships) seeded from the NPC's seed and its **M11b role** (`data/defs/roles.json` already plans an "AI behaviour profile" per role). DNA stays appearance-only, so no DNA schema change | Sub-plan 01 M11b; `CLAUDE.md` DNA versioning rule |
| 11 | "Consistent identity" | Identity = the NPC's DNA (face, body, outfit, M13 generator) + voice set + profile, all from one seed, kept for the NPC's lifetime and persisted for important NPCs | Sub-plan 01 M13 (seeded NPC generator) |
| 12 | Randomness "among the top few options" | Randomness is **seeded** (per NPC, per event), and decisions iterate in a fixed order (no unordered containers in decision paths), so a server run can be replayed and tested | Same reasoning as `CLAUDE.md`'s determinism rule for physics and characters; needed for server tests and replays |
| 13 | Persistent damage, grudges, dead shopkeepers "saved and last" | Persistence goes through the **Phase 6 persistence service**. Short-lived consequences live in server memory with timers. The persistent economy across servers (master plan §1) means shared facts (a shop's reputation) must be defined per server or globally: **§10, C4** | Master plan Phase 6 |
| 14 | Street tests as playtests | Each street test becomes an **automated, headless scenario test** with a measurable pass condition (§9.1), plus a user playtest at review gates | `CLAUDE.md`: never mark done what wasn't verified |
| 15 | "Controls respond within a few frames" | Concrete target: input → visible motion ≤ 2 frames at 60 fps (~33 ms) on the client, with **client-side prediction** of the player's own movement (master plan §3.6) | Measurable; fits the netcode plan |
| 16 | Voice lines, animations, animals, sounds | Same asset rules as everything else: CC0/permissive only, a `LICENSES.md` row per asset, downloads only with the user's OK. AI voices only from models whose official licence is verified and permissive, and never cloned from a real person (§10, C3) | `CLAUDE.md` asset rules |
| 17 | Pathfinding, flow fields, utility AI | Our own code. Any navigation library (for example a navmesh generator) isn't on sub-plan 01 §1's list, so it needs the user's OK first | `CLAUDE.md` library rule |
| 18 | One player's actions change the shared world | Design rule for a shared server: consequences are **local and time-limited** by default (an area stays tense for minutes, a shop shutters for a while), so one player can't permanently ruin a street for 31 others. Lasting consequences are reserved for things the design allows (§10, C4) | Online play; master plan pillar 2, "drop in, have fun in 30 seconds" |

---

## 1. Vision and pillars

**Each player should feel like a person inside a real place, not a god walking through a set.** The world notices them, remembers them, and reacts in ways that make sense, even when nobody scripted that exact moment.

| Pillar | What it means | Player should think |
|---|---|---|
| **Everything reacts** | Every action (push, shout, crash, draw a weapon, help someone) gets a visible, sensible response from people and the world | "They noticed that." |
| **People are people** | NPCs have routines, moods, personalities, friends and memories; they act on their own goals, not just around players | "That guy has his own life." |
| **Consequences stick** | Damage, reputation, relationships and crime outcomes last for a sensible time; the world doesn't reset when you look away | "I should be careful." |
| **Nothing breaks the illusion** | No pop-in crowds, no frozen bystanders, no NPC ignoring a car on fire, no impossible physics | "This feels real." |
| **Grounded but fun** | Realistic reactions, but players keep freedom, chaos and humour: a grounded sandbox, not a simulator | "I wonder what happens if..." |

These sit under the master plan's pillars (§1): "every chase is a story" and "drop in, have fun in 30 seconds" still win ties.

**Design test for every feature:** if a real person saw this happen on a real street, what would they do? If our NPCs don't do roughly that, the feature isn't done.

---

## 2. The golden rules (never contradict these)

Every system, robbery, event and asset follows these. **A feature that breaks a golden rule gets fixed or cut, even if it's fun.** Phase sub-plans list which rules each milestone touches, and reviews check them.

1. **No action without a reaction.** If a player does something another person would notice, someone notices. Silence only if no one could plausibly have seen or heard it.
2. **Reactions match the cause.** A bump gets an annoyed look; a punch gets fight or flight; a gunshot clears the street. Never a huge reaction to a tiny cause, or none to a big one.
3. **NPCs only know what they could know.** They react to what they saw, heard or were told, never to hidden game state. A witness who didn't see your face can't describe it. (Player cops get the heat system's information by design: change 4.)
4. **Memory is consistent.** Someone who was wronged remembers for a sensible time. The shopkeeper you robbed doesn't greet you warmly five minutes later.
5. **Groups act like groups.** Friends, couples, families and gangs react together: they defend, follow, comfort or flee as a unit.
6. **Physics is honest.** Heavy-looking things are heavy, breakable-looking things break, damage stays. No invisible walls where something looks passable.
7. **The world keeps going without the player.** People commute, shops open and close, weather changes and events happen whether or not anyone watches (on the server: virtual tier, §7).
8. **No pop-in, no reset.** Crowds, cars and damage don't vanish or reset in view of **any** player. Anything removed is removed off-screen.
9. **Consistent identity.** Each NPC keeps the same face, voice, clothes and personality for as long as they exist, and reacts in character (a nervous person doesn't suddenly start a fight).
10. **Scripted moments obey the world.** Robberies, heists and events use the same systems as everything else and never force NPCs to ignore what's happening around them.
11. **Show consequences through the world, not UI.** Prefer reactions, body language, dialogue and sound over pop-up text. Gameplay-critical information stays readable in the UI (change 8).
12. **Fun wins ties, realism wins contradictions.** If realism makes something tedious, simplify it, but never in a way that makes the world contradict itself.
13. **The server decides, the client shows** (added). Any NPC outcome that affects gameplay is decided on the server from server-side facts. A client can't claim "I apologised" or "nobody saw me". It sends inputs, and the server judges them.

---

## 3. Reaction examples (the level of detail we expect)

These are worked examples, not scripts. Each one must **come out of the general systems in §4–§5**, so similar situations nobody wrote down also behave correctly.

### Example: a player pushes an NPC who is with friends
1. **The hit (0–0.5 s):** a physics-driven stumble from push strength and direction, built from sub-plan 01 M7c (impact model, balance controller, recovery steps, falls). Pushed hard near a kerb or wall, they can fall. A drink, phone or bag can drop.
2. **Appraisal (0.5–1.5 s):** the NPC turns toward the pusher and evaluates what it actually perceived. Was it an accident (the player was running or standing still)? Is the player armed, bigger, in a group, in a police uniform? What's my personality (timid, proud, aggressive)? Am I drunk or tired?
3. **Response options** (picked by personality + situation, seeded randomness):
   - Timid: steps back, mutters, walks away faster, glances back.
   - Normal: "Hey! Watch it!", a hand gesture, waits for an apology.
   - Proud/aggressive: gets in the player's face, pushes back, may start a fistfight.
   - Sees a weapon: hands up, backs away, then flees and reports it.
4. **Friends react as a group (1–3 s):** friends turn, ask "You okay?", step closer. Depending on personality and loyalty, one holds the victim back ("Leave it, not worth it"), one squares up beside them, one films on a phone. If a fight starts, loyal friends join; others back off and shout.
5. **Bystanders (1–5 s):** nearby people look over, stop walking, comment to each other. A few film it. If a fight breaks out, a loose ring forms at a safe distance. Someone may call the police if it turns violent.
6. **The player's next move changes everything:** an apology emote calms things; pushing again escalates; drawing a weapon makes the group scatter (friends drag the victim away).
7. **Memory (minutes to days):** the victim and friends remember the player's face and clothes. Seeing them again: glares, comments or avoidance; a gang member might come back with backup. If a crime happened, witness descriptions feed the police and heat system.

### More situations

| Player does | Nearby NPCs | Groups / friends | World / systems |
|---|---|---|---|
| Bumps someone while walking | Brief look, "excuse me" or an annoyed sigh, by mood | Partner glances too | Nothing lasting |
| Stands too close / stares | Uncomfortable, steps away, "Can I help you?" | Friends close ranks | Nothing unless repeated (then hostility) |
| Helps someone (picks up a dropped item, stops a mugger) | Thanks, smiles, maybe a small tip | Friends thank too | Small local reputation boost |
| Draws a gun in public | Freeze, hands up, run, hide behind cover; some call police | Parents grab children; couples run together | Police alert after a call; shops close shutters |
| Fires a gun | Panic spreads outward, people drop flat or flee; cars swerve, some drivers abandon cars | Groups flee together, may get separated and shout for each other | Heat/wanted rises; the area stays tense and emptier for a while |
| Crashes into an NPC car | Driver gets out: checks damage, angry, asks for insurance details, or calls police; may chase if you flee | Passengers check on each other | Traffic jams build, honking, rubberneckers slow down |
| Hits a pedestrian with a car | Screams, people rush to help or film; some chase the car | Friends rush to the victim | Ambulance comes for the injured/downed NPC (C2); witnesses report plate and colour |
| Enters a shop with a weapon out | Clerk nervous, hand near alarm or phone; customers leave | — | Shop may refuse service; police on alarm |
| Wears bloody / torn / dirty clothes | People stare, step aside, ask if you're okay | — | Clerks suspicious |
| Drives on the pavement | People jump aside, shout, throw things | — | Police take interest if they see it |
| Is friendly (greets, compliments) | Responds in kind by mood; may chat | — | Builds familiarity with regulars |
| Rain starts | Umbrellas open, people speed up, shelter under awnings | Couples share an umbrella | Wet roads, fewer pedestrians |
| Night falls | Different population: nightlife, fewer families, more nervous people in dark areas | Groups stick closer | Some shops close, bars fill |
| Several players cause trouble in one area | Reactions stack and spread (the brain weighs every nearby player) | Groups flee the most dangerous one | Area tension is shared, local and time-limited (change 18) |

---

## 4. NPC brain

**Every NPC, from a pedestrian to a gang boss, runs the same loop.** Only personality, memory and relationships differ, which makes reactions varied but consistent.

```
 perceive ──► appraise ──► feel ──► decide ──► act
    ▲                                          │
    └──── other NPCs perceive this action ◄────┘
```

An NPC's own reaction is an event other NPCs can perceive, so one push can ripple down a whole street.

### Parts of the brain

| Part | What it holds | Notes |
|---|---|---|
| **Perception** | Sight cone (narrow when focused, wider when alert), hearing radius per sound type (footsteps < shout < crash < gunshot), plus "told by" events from other NPCs and phones | Respects walls, darkness, distance and distraction (phone, conversation). Uses the server's physics queries (sub-plan 01 M6 raycasts) and level data, never render data |
| **Appraisal** | Turns raw events into meaning: accident or attack? threat level? who's responsible? does it affect me, my group, my property? | Uses only what the NPC perceived (rule 3) |
| **Personality** | 5–6 traits, 0–1: bravery, temper, sociability, curiosity, honesty, loyalty; plus role (civilian, shopkeeper, cop, gang member) | Seeded at spawn from the NPC seed and the M11b role's behaviour profile; persists for that NPC's life (change 10) |
| **Emotions** | Fear, anger, curiosity, happiness, stress; rise from events and fade over time | Drives body language, voice tone and decisions. Replicated to clients as small quantised values (master plan §3.6 bandwidth) |
| **Needs + routine** | Daily schedule (work, eat, shop, home, nightlife) and needs (hunger, rest, social) | Keeps the world moving without players (rule 7) |
| **Memory** | Recent events with who/what/where/when and importance; the **perceived description** of people involved (face seen or not, outfit, vehicle, plate seen or not); decays unless important | Small fixed-size buffer per NPC, no per-tick allocations; important memories go to persistent storage (Phase 6) |
| **Relationships** | Links to friends, family, partner, coworkers, gang; opinion of **each player** (−1 to +1, keyed by player id) | Defines who joins in, who defends, who mourns |
| **Decision** | Utility AI: scores each possible action (ignore, comment, confront, help, flee, call police, film, fight) from emotions + personality + context; picks among the top few with seeded randomness | Varied without being robotic; replayable on the server (change 12) |
| **Action layer** | Animation, active ragdoll (M7c), look-at, facial expressions (M8 FACS), barks, phone use | The server decides the action; clients render it. The same character runtime as players (sub-plan 01) |

### Groups
- Groups (friends, couples, families, gangs, coworkers) have a **shared state**: a leader, a formation, a group mood, and a group decision that members follow with individual variation.
- When one member is affected, the group gets an event too. Members act by loyalty and bravery: defend, de-escalate, flee together or call for help.
- Separated members look for each other and regroup afterwards.

### Smart objects and places
Objects and places **advertise what they offer** (a bench offers rest, a food stand food, an ATM money, a bar company). NPCs pick from what's nearby, so new content works without new AI code. Advertisements are data (`data/defs/`, cooked like other defs, master plan §2). Places can also hold reactions: a crime scene attracts onlookers; a fight attracts a ring of watchers.

### Description model (what a witness can report)
A witness's report is a struct of **perceived** attributes, each present only if perceived: face (yes/no + how clearly), outfit colours and types (from the M11 outfit), build and height (from DNA), vehicle model, colour and plate (partial or full), direction of travel, time. Changing outfit or vehicle makes old descriptions match less (street test 7). The server computes matches from the player's **server-side** state.

---

## 5. World systems that react

**The city is a set of systems that listen to the same events.** A gunshot is one event; crowds, traffic, police, shops, news and memory each respond in their own way.

**Event bus (server):** every notable action creates a world event with type, position, loudness, severity, instigator and witness list. Systems subscribe to what they care about. Events are processed **per area** (master plan §3.5 grid cells), so a gunshot updates a whole zone's panic once instead of every NPC checking separately. Fixed-size event pools, no per-tick allocations, a Tracy zone per stage.

| System | Reacts to | How | Phase |
|---|---|---|---|
| **Crowds** | Fights, weapons, crashes, performances, accidents | Panic spreads outward like a wave; onlookers form a safe-distance ring; people film; areas stay quieter for a while after violence | 3 (world) + 5 |
| **Traffic** | Crashes, blocked roads, gunfire, chases, pedestrians on the road | Honking, lane changes, jams that build and clear, drivers fleeing or abandoning cars, road rage at bad driving | 4 (traffic AI) |
| **Police (NPC) + heat** | Witness reports, calls, crimes they see | NPC police investigate with **only the descriptions witnesses gave**; search the last known area; changing outfit or car helps lose them; response scales with the crime. The same reports drive the heat/bounty system player cops see | 5 |
| **Emergency services** | Injuries, fires, wrecks | Ambulances, fire trucks and tow trucks arrive and clear scenes; wrecks never vanish in view | 5 |
| **Reputation** | What witnesses saw you do | Local reputation per neighbourhood and per faction (gangs, shopkeepers, police): greetings, prices, help or hostility change. Server-validated (economy rule) | 5 + 6 |
| **Economy + shops** | Robberies, reputation, time of day | Shops shutter after trouble, refuse service, raise prices for disliked customers, open/close on schedule. All prices and refusals server-side | 5 + 6 |
| **News + phones** | Big incidents | NPCs talk about recent events; an in-game social feed; messages on the player's phone | 5 |
| **Environment** | Physical actions | Persistent damage (broken glass, bullet holes, skid marks) that workers clean up over time, never instantly in view | 3 + 5 |
| **Weather + time** | Clock and weather | Different populations and behaviour by hour; rain changes clothing, umbrellas, driving speed and where people go | 3 (time of day, rain) |
| **Animals** | Noise, threats, food | Birds scatter from gunshots, dogs bark at strangers and react to their owner's mood | Later (needs CC0 animal assets) |

**Persistence rule:** important consequences (a destroyed shop front, a gang grudge, an injured shopkeeper off work) are saved and last for a designed time. Minor ones fade on sensible timers. Which facts are global across servers and which are per server is C4.

---

## 6. Player feel

**Each player's own body should feel as real as the world:** weighty, responsive and full of small details.

- **Movement:** weight and momentum (no instant 180° turns at a sprint), foot planting with IK on stairs and slopes (sub-plan 01 M5 IK), bracing against walls, stumbling when bumped in crowds (M7c). Input → visible motion **≤ 2 frames at 60 fps** with client-side prediction: realism never makes input feel laggy.
- **Physical contact:** shoulders brush through crowds with small push reactions both ways; players can push, grab, shove and hold doors; NPCs react physically (M7c active ragdoll + animation blend). Outcomes (who fell) are server-authoritative.
- **Camera:** gentle follow with weight, slight sway on foot, shake only on real impacts, cinematic framing in conversations, never clipping through walls.
- **Interaction system (our own design):** context actions on any NPC (greet, antagonise, ask, apologise, intimidate, help). The options and their tone depend on the player's state (armed, injured, wanted, team) and on distance, line of sight and whether the NPC is busy.
- **Audio:** footsteps by surface and shoe type, breathing when tired, a crowd murmur that reacts (goes silent after a gunshot), voices with distance and occlusion, city ambience by district and hour. Through SDL3 audio and our own `engine/audio` (client-only module).
- **Feedback:** a minimal HUD. Consequences show through NPC reactions, sound and camera first. Gameplay-critical info stays readable (change 8).
- **Character state shows:** sweat, dirt, wet clothes in rain, torn clothes, limping when hurt (blood: C2). NPCs react to all of these. Rendering through the M9 skin compositor overlays and M11 clothing.
- **Small rituals:** eating, drinking or smoking animations, phone use, sitting on benches, leaning on walls, so players can live in the world, not just pass through it. Animations come from our procedural systems or CC0 mocap the user approves (sub-plan 01 M5).

---

## 7. Performance: keeping a living world fast

**Full brains only where a player can see and interact; cheap but believable behaviour everywhere else.** Promote and demote NPCs smoothly so nobody visibly changes behaviour.

| AI tier | Who | Brain | Update rate (starting values) |
|---|---|---|---|
| Hero | NPCs interacting with any player, within ~15 m | Full loop: perception, emotions, memory, utility decisions; full animation + active ragdoll on clients (M7c cap) | Every server tick (30 Hz) |
| Near | Within ~50 m of any player and visible | Full loop with simpler perception; group logic | 10–15 Hz, staggered |
| Crowd | 50–150 m | Simple state machine (walk, idle, panic, flee, gawk) driven by area events | 2–5 Hz, animation time-sliced on clients |
| Far | 150 m+ | Instanced crowd rendering (M13 baked NPCs), flow-field movement, no individual decisions | 0.5–1 Hz |
| Virtual | Away from every player | Schedule + location only ("at work until 17:00"); important memories kept | On demand |

Tiers are chosen per NPC by its distance to the **nearest** player, so 20 players spread over the city multiply the hero/near population. Plan for that: caps per tier per server, with graceful demotion when a cap is hit.

**Rules**
- AI runs on the job system across all cores, with batched pathfinding and flow fields for crowds instead of one path per person (master plan §3.3).
- Events are processed per area, not per NPC.
- Memory is small and fixed-size per NPC; only important memories (crimes, grudges) persist when the NPC despawns.
- Promotion is seamless: an NPC entering a higher tier inherits the lower tier's state (already panicking stays panicking).
- No general heap allocations per tick after warm-up (`CLAUDE.md`).
- **Budgets** (master plan §3 wins): client AI (visual layer, crowd animation) inside the 1.0 ms "AI peds/traffic" critical-path line at minimum spec; server AI inside the server's tick budget. The spec's proposed 3 ms is C1.
- **Perf scenario** in `tests/perf/`: a shootout in a crowded square (hundreds of NPCs, several players), run headless on the server build and with the client, reported by `tools/perfreport`, and gated in CI like the other scenarios (master plan §3.8).
- NPC state replication stays inside the bandwidth budget (≤ 64 kbps down typical per client): relevancy by distance and tier, quantised state, events sent once.

---

## 8. Techniques we use (from published talks; nothing copied)

Background only. These are the public techniques this design builds on. We copy no game's design, content, names, dialogue or animations.
- **Utility AI with smart objects that advertise what they offer**, choosing randomly among the top-scoring options (life-simulation games, public GDC/industry talks).
- **Cheap crowd tiers that still react**, heavy job-system parallelism and animation time-sliced across frames (public talks on large stealth-game crowds).
- **AI level of detail and budgets planned from day one** for thousands of NPCs at 60 fps (public GDC talk on an open-world RPG).
- **Keep the player the most important actor.** An ambient AI that plays better than the player is a known trap: NPCs feel alive, but players drive the story.

---

## 9. Acceptance tests and where each part is built

### 9.1 Street tests (each one an automated headless scenario + a user playtest)

| # | Street test | Automated pass condition (starting values, tuned per phase) |
|---|---|---|
| 1 | Push a lone timid NPC | Stumble (M7c), a "react" action within 1.5 s, then walking away; seeing the same player again within 1 game hour gives a hostile/avoid action |
| 2 | Push an NPC in a group of 3 | Every group member changes action within 2 s; at least one bystander in range looks over |
| 3 | Draw a gun in a busy square | No NPC with line of sight to the weapon is still in a normal walk state after 2 s |
| 4 | Fire a gun | Panic reaches every NPC within hearing radius in order of distance; traffic in range reacts; area pedestrian density stays below baseline for N minutes |
| 5 | Crash into a parked car with the owner nearby | Owner reacts; owner memory holds the player's vehicle description |
| 6 | Commit a crime with no witnesses | Police and heat receive no description (empty report) |
| 7 | Change clothes after being described | Description match score for the player drops below the identification threshold |
| 8 | Rob a shop, come back the next game day | Clerk recognises the player (memory hit) and acts on it |
| 9 | Walk around covered in dirt/blood (C2) | NPCs in sight change action (stare, step aside, ask) |
| 10 | Watch a street for 10 game minutes | Routines and conversations run; no NPC frozen longer than its idle limit; **no spawn or despawn inside any player's view** |
| 11 | Two players, one causes trouble (added) | NPCs react to the right player; the other player's opinion and reputation don't change |
| 12 | Client sends a forged "apologise" or "not seen" (added) | The server ignores it; the outcome matches the server's own facts |

### 9.2 L-milestones, placed in the phases (each one goes into that phase's sub-plan)

| Milestone | Content | Built in | Needs |
|---|---|---|---|
| **L1 Foundation** | Event bus, perception, simple emotions, utility decisions; push/bump reactions for single NPCs | Phase 2 (server) test level; a single-player sandbox prototype is possible earlier on top of M7c and M13 only if the user asks | Sub-plan 01 M7c (reactions), M13 (NPC generator); server build |
| **L2 Groups + memory** | Group behaviour, NPC memory of each player, bystander reactions, description model | Phase 2 → 5 | L1; M11 outfits (descriptions) |
| **L3 Crowds** | Crowd tier, panic waves, onlooker rings, AI LOD and promotion, flow fields | Phase 3 | City + cell streaming; M13 baked NPCs |
| **L4 City systems** | NPC police with witness descriptions feeding heat, traffic reactions, shops, reputation | Phases 4 + 5 | Traffic AI (Phase 4), heat/arrest (Phase 5) |
| **L5 Life** | Routines and smart objects, day/night and weather populations, news and phone chatter | Phases 3 + 5 | Time of day + rain (Phase 3) |
| **L6 Polish** | More barks, animations and reactions; tuning with the street tests; persistence of important consequences | Phases 5–7 | Persistence service (Phase 6) |

---

## 10. Conflicts and open questions for the user

**Conflicts with the master plan (the master plan stays as it is until you decide)**
- **C1 AI budget.** The spec asks for ≤ 3 ms of AI CPU per frame; the master plan gives "AI peds/traffic" 1.0 ms on the client's critical path at minimum spec. Suggestion: keep 1.0 ms on the critical path, allow up to 3 ms total spread over job workers, and set a separate server AI budget in sub-plan 02. Change the master plan to say so?
- **C2 How dark should consequences go?** (Also the spec's first open question.) The master plan leans non-lethal (downed → arrest/respawn). Can NPCs, or important NPCs, die permanently? Is there blood? This also affects the age rating.
- **C4 Shared world, persistent consequences.** With about 20 players per server and an economy shared across servers: are grudges, reputations and shop states per server or global, and how long do they last?

**Open questions (from the spec)**
- **C3 Voice lines:** recorded actors (user-supplied, licensed), AI voices (only with a verified permissive licence, no cloned real voices), or text-only barks?
- **C5 Reputation per protagonist or shared?** Each player has one character, so is reputation per character, per account, or per team (cop vs robber)?

---

## Sources
The original spec linked press articles and talks about other games. They're background for §8 only, aren't requirements, and nothing from them is copied. The user's original file is "Game Feel & Living World Spec" (2026-11-29).
