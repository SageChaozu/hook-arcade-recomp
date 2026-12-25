# Hook Recompiled

**Irem's 1992 arcade beat 'em up *Hook*, running natively on Windows.**

This isn't an emulator running the game. The arcade program was translated into C
(a *static recompilation*) and runs as a normal Windows program, the way N64
recompilations do. Since 0.5.0 the arcade board underneath it is native too:

- **The picture** is drawn whole each frame by a new renderer, from what the game
  put in the video chips. So it can go **widescreen**, scale up with **edge
  filters**, and draw the HUD and text at **high resolution**.
- **The sound** is the game's sound program rewritten in C, playing the arcade's
  own sound chips. So **music packs** can replace any tune, effect or sample.
- **The game itself** can be helped along: **No Slowdown** when the screen is busy,
  and enemies that come in from further out in widescreen.

With the native picture and sound (the defaults), the arcade game is still
pixel-identical to MAME, frame for frame. The model of the arcade's chips that
earlier versions ran on is kept as a switch (`F9` picture, `F10` sound), for
comparison and for checking. On top of the arcade game you get online play for up
to four players, an optional remixed **Plus** mode, training tools, a colour
editor, save states, rewind and replays. Since 0.6.0 you can earn the arcade game's
**RetroAchievements** too (casual mode).

<p align="center">
  <a href="https://www.youtube.com/watch?v=pPM_0_xGyS8" title="Watch the trailer on YouTube">
    <img src="https://img.youtube.com/vi/pPM_0_xGyS8/maxresdefault.jpg" alt="Hook Recompiled trailer" width="720">
  </a>
  <br>
  <sub>▶ <a href="https://www.youtube.com/watch?v=pPM_0_xGyS8"><b>Watch the trailer</b></a> (opens YouTube)</sub>
</p>

> [!IMPORTANT]
> **No game files are included.** You need your own copy of the arcade ROM set,
> MAME's `hook.zip` (Hook, World version), `hooku.zip` (US) or `hookj.zip` (Japan).
> This project does not provide ROMs, will
> not say where to get them, and will close any issue that asks.

---

## Contents

- [Quick start](#quick-start)
- [The native picture and sound](#the-native-picture-and-sound)
- [The ROM set you need](#the-rom-set-you-need)
- [Controls](#controls)
- [The menus at a glance](#the-menus-at-a-glance)
- **Guides**
  - [Guide 1: Your first game](#guide-1-your-first-game)
  - [Guide 2: Playing online with friends](#guide-2-playing-online-with-friends)
  - [Guide 3: Plus mode and the new moves](#guide-3-plus-mode-and-the-new-moves)
  - [Guide 4: Training and the on-screen displays](#guide-4-training-and-the-on-screen-displays)
  - [Guide 5: Making your own colours](#guide-5-making-your-own-colours)
  - [Guide 6: Practice, a training room for combos](#guide-6-practice-a-training-room-for-combos)
  - [Guide 7: Widescreen, filters and music packs](#guide-7-widescreen-filters-and-music-packs)
  - [Guide 8: RetroAchievements](#guide-8-retroachievements)
- [Troubleshooting and FAQ](#troubleshooting-and-faq)
- [Files the game keeps](#files-the-game-keeps)
- [Building from source](#building-from-source)
- [Legal and credits](#legal-and-credits)

---

## Quick start

1. **Download** the latest `Hook-x.y.z-win64.zip` from the
   [Releases](../../releases) page and unzip it anywhere (for example
   `C:\Games\Hook`). Keep the files together, including the `assets` folder.
2. **Run `hook.exe`.** If Windows SmartScreen warns about an unrecognised app,
   choose **More info → Run anyway**. The program isn't code-signed.
3. **Point it at `hook.zip`** (or `hooku.zip` / `hookj.zip`, see below). It searches beside the program, in a `rom` or
   `roms` folder there, and in your Downloads, Desktop and Documents. If it
   finds nothing, a file browser opens by itself. You can also drag the zip onto
   the window. The choice is remembered.
4. **Wait for the first launch to finish.** The title screen's pictures are built
   from your ROM set, which takes a few seconds behind a loading bar, the first
   time only (and once more for each other version you load).
5. Choose **Play → Arcade** for the original game, or **Play → Plus** for the
   remix. Press **5** to insert a coin and **1** to start, or **Back** and
   **Start** on a controller.

> [!TIP]
> Requirements: Windows 10 or 11, 64-bit. Any reasonably recent PC is enough. A
> controller is recommended but not required.

---

## The native picture and sound

| Feature | Where | What it does |
|---|---|---|
| **Native renderer** | Settings → Video → **Renderer** (`F9`) | Draws each frame whole from the video chips' state. **Native** is the default; **Board** imitates the chips, as versions before 0.5.0 did. Identical pictures at the arcade's size |
| **Filter** | Settings → Video → **Filter**, **Filter Scale** | The picture at 2×, 3× or 4× with smoothed pixel-art edges: **Sharp Edges** or **Soft Edges**. No new colours are made up. **Off** (the default) is the arcade's own pixels |
| **High-Res HUD & Text** | Settings → Video | The players' panels and the game's writing get smooth edges at high resolution, even with the filter off |
| **Widescreen** | Settings → Video → **Widescreen** | **16:10** or **16:9**: more of each scene to the sides. Enemies come in from outside the wider picture, and you can walk all of it, boss fights included |
| **HUD at the Edges** | Settings → Video | In widescreen, the players' panels move out to the picture's edges (on by default) |
| **Native sound driver** | Settings → Audio & Music → **Sound Driver** (`F10`) | The game's sound program rewritten in C, playing the same sound chips. **Native** is the default; **Board** runs the arcade's sound processor |
| **Music packs** | Settings → Audio & Music → **Music Pack** | Your own music, effects or voice samples in place of the game's; anything a pack leaves out plays as the original (see [Guide 7](#guide-7-widescreen-filters-and-music-packs)) |
| **No Slowdown** | Settings → Arcade Switches → **No Slowdown** | The game's processor runs fast enough that it never slows down when the screen is busy |
| **Display** | In-game menu → **Display** | Hit boxes, enemy health (the enemy's face and a life bar), inputs and state names, in any game. Only on your screen, even online |

Widescreen and No Slowdown change how the game plays, so they're rules of the
game: a game keeps the setting it started with, replays remember it, and online
the host's applies to everyone. The others only change what you see and hear.

---

## The ROM set you need

| | |
|---|---|
| **File** | `hook.zip` (World), `hooku.zip` (US) or `hookj.zip` (Japan) |
| **Game** | Hook, Irem 1992, M92 hardware |
| **MAME short name** | `hook`, `hooku` or `hookj` |
| **Files inside** | 15 ROMs, matched by CRC, so file names inside the zip don't matter |
| **Unzipped is fine** | pick any one file in the folder of unzipped ROMs |

If every ROM in your set matches the [exact ROM list](#exact-rom-list) below,
it will work here, whatever the files are called. Older sets with the old file
names work too.

**All three versions play.** Each one's program is translated on its own and
checked against MAME frame by frame. The differences are the arcade's own:
- the US version opens its attract mode with the story;
- the Japanese version has its own colours for the Lost Boys and its own
  attract order.

Everything in this program works with all three: Plus, Training, the costume
editor, online play, replays and save states.

- **US or Japanese set:** MAME usually keeps these "split". `hooku.zip` and
  `hookj.zip` hold only the few files that differ from World, so keep
  `hook.zip` in the same folder, as MAME does. A merged or non-merged set works
  by itself.
- **Merged set:** if your `hook.zip` holds all three versions, it plays World.
- **Online:** everyone must use the same version. Their check words differ.
- **Replays and save states:** these belong to the version they were made on,
  and another version will refuse to load them.

**Check words.** Once a set is loaded, the launcher shows something like:

```
ROM SET: HOOK (WORLD)  [HOOK]
CHECK WORDS: PLANK SILVER SILVER
ID E39F-1C67 - VERIFIED
```

The three check words are a fingerprint of all 15 ROMs. Two people can play
online together only if their words match, so compare them over voice chat
before you connect.

### Exact ROM list

These are the ROMs the program checks for, with the checksums MAME 0.289 uses.
Use them with a ROM manager (ClrMamePro, RomVault and so on) if your set is
refused. The names are MAME 0.289's, with older names in brackets. Names don't
matter here, only the checksums.

<details>
<summary><b><code>hook.zip</code></b>: Hook (World), the parent set, 15 ROMs</summary>

| File (older name) | Size | CRC32 | SHA-1 | Holds |
|---|---:|---|---|---|
| hook_-h0-d.ic25 (h-h0-d.3h) | 262,144 | `40189ff6` | `ed86a566f0f47c03dd0628cda8b31a167788116c` | main program |
| hook_-l0-d.ic38 (h-l0-d.3h) | 262,144 | `14567690` | `74ddc300e81b006fdc57a4a86f5f178a30732dd8` | main program |
| hook_-h1-.ic24 (h-h1.rom) | 131,072 | `264ba1f0` | `49ecf9b3e5375629607fb747abe264406065580b` | main program |
| hook_-l1-.ic37 (h-l1.rom) | 131,072 | `f9913731` | `be7871d6843e76f66fae6b501c5ee83ccc366463` | main program |
| hook_-sh0-.ic27 (h-sh0.rom) | 65,536 | `86a4e56e` | `61163010e713be64368a4126f17d33cbdcf0c5ed` | sound program |
| hook_-sl0-.ic28 (h-sl0.rom) | 65,536 | `10fd9676` | `1b51181a8f0711997e107e9a8b8f44341d08ea81` | sound program |
| hook_-c0-.ic4 (hook-c0.rom) | 262,144 | `dec63dcf` | `e9869110f832d782c460b123928b042c65fdf8bd` | background tiles |
| hook_-c1-.ic3 (hook-c1.rom) | 262,144 | `e4eb0b92` | `159da3ec973490a153c69c96c1373cf4e0290736` | background tiles |
| hook_-c2-.ic2 (hook-c2.rom) | 262,144 | `a52b320b` | `1522562239bb3b93ef552c47445daa4ee021495c` | background tiles |
| hook_-c3-.ic1 (hook-c3.rom) | 262,144 | `7ef67731` | `af0b0ee6e1c06af04c609af7e077d4a7d76d8817` | background tiles |
| hook_-000-.ic33 (hook-000.rom) | 1,048,576 | `ccceac30` | `16e2b4393840344debe869034135feead7450184` | sprites |
| hook_-010-.ic34 (hook-010.rom) | 1,048,576 | `8ac8da67` | `a9b962cb0bc0d8bc3bda8a0ed1ce06641d666b41` | sprites |
| hook_-020-.ic35 (hook-020.rom) | 1,048,576 | `8847af9a` | `f82cdbd640fac373136219422172ca9fbf5d1830` | sprites |
| hook_-030-.ic36 (hook-030.rom) | 1,048,576 | `239e877e` | `445e1096619c4e3a2d5b50a645fd45bd7c501590` | sprites |
| hook_-da-.ic11 (hook-da.rom) | 524,288 | `88cd0212` | `789532f5544b5d024d8af60eb8a5c133ae0d19d4` | sound samples |

</details>

<details>
<summary><b><code>hooku.zip</code></b>: Hook (US), 2 ROMs of its own, the rest from <code>hook.zip</code></summary>

| File (older name) | Size | CRC32 | SHA-1 | Replaces |
|---|---:|---|---|---|
| hook_-h0-c.ic25 (h-h0-c.3h) | 262,144 | `84cc239e` | `0a3011cd64cd27336b967b1b2446c8916b8be8e7` | hook_-h0-d (main program) |
| hook_-l0-c.ic38 (h-l0-c.5h) | 262,144 | `45e194fe` | `2049f242ea3058d42004bafb8b208759020be5bc` | hook_-l0-d (main program) |

</details>

<details>
<summary><b><code>hookj.zip</code></b>: Hook (Japan), 4 ROMs of its own, the rest from <code>hook.zip</code></summary>

| File (older name) | Size | CRC32 | SHA-1 | Replaces |
|---|---:|---|---|---|
| hook_-h0-g.ic25 (h-h0-g.3h) | 262,144 | `5964c886` | `fe15f328d0e62b6be09c8ae9892f5b669585fcdb` | hook_-h0-d (main program) |
| hook_-l0-g.ic38 (h-l0-g.5h) | 262,144 | `7f7433f2` | `e85c170332ed7195e713fd5a2a20c97d56a7297b` | hook_-l0-d (main program) |
| hook_-sh0-a.ic27 (h-sh0-a.3l) | 65,536 | `bd3d1f61` | `0c884a0b5519f9c0823128872baf7b0c4078e5c4` | hook_-sh0- (sound program) |
| hook_-sl0-a.ic28 (h-sl0-a.3n) | 65,536 | `76371def` | `b7a86fd4eecdd8a538c32e08cd920c27bd50924b` | hook_-sl0- (sound program) |

</details>

**PAL files are not needed.** Recent MAME versions also list five 279-byte PAL
chip dumps under `hook`: `m92_a-3m-.ic11`, `m92_a-7j-.ic41`, `m92_a-9j-.ic51`,
`m92_d-3j-c.ic26` and `m92_d-3p-.ic29`. This program never reads them, so a set
without them works here, even though MAME's own audit calls it incomplete.

---

## Controls

Everything can be rebound in **Settings → Controls**.

### Game buttons

| Action | Player 1 keys | Player 2 keys | Player 3 keys | Controller |
|---|---|---|---|---|
| Move | Arrow keys | `I` `J` `K` `L` | Keypad `8` `4` `5` `6` | D-pad or left stick |
| Attack | `Z` | `U` | Keypad `7` | **A** (or **X**) |
| Jump | `X` | `O` | Keypad `9` | **B** |
| Super (Plus only) | `C` | `P` | Keypad `+` | **Y**, **LB** or **RB** |
| Start | `1` | `2` | `3` | **Start** |
| Insert coin | `5` | `6` | `7` | **Back** / **View** |
| Reset Training (Practice only) | `R` | | | **Right stick click** |
| Save State / Load State | `F5` / `F7` (all players) | | | not set: bind one in Settings → Controls |

- **Player 4** has only Start (`4`) and Coin (`8`) on the keyboard by default.
  Use a controller, or bind the keys in Settings → Controls.
- Each player plays on **either** the keyboard **or** one controller, not
  both. Controllers go to players 1-4 in the order they're connected; a player
  with no controller uses the keyboard. To change it, select the player in
  Settings → Controls and press **Left** or **Right** to step through the
  connected controllers and Keyboard. Whoever had that controller gets this
  player's old one. The menus always work from the keyboard and every
  controller, whatever this is set to.
- **Changing the controls:** in Settings → Controls, choose a player, then a
  button, and press the new key **or** controller button (triggers work too).
  Each button has one key and its own controller buttons, shown as
  `key | pad`. On that page **Left** clears the key, **Right** clears the
  controller button, and **Defaults** puts that player's controls back. The
  left stick always moves.
  - **Open the Menu** can be bound to an extra key or controller button. `Esc`,
    **Guide** and **Start + Back** always open the menu as well.
  - The page shows that player's controller and the buttons held on it right
    now, and warns when a key or button does two things.
  - The menus themselves always use the arrows/D-pad, Enter/A and Esc/B, so a
    bad binding can't lock you out of them.
- **Super** is Plus mode's own button: it does your Super Combo when the super bar
  is at least half full, and your Hyper Combo when it is full. The Special Attack is **Attack + Jump** together, as in the
  arcade game.

### Hotkeys

| Key | What it does |
|---|---|
| `Esc`, the controller's **Guide** button, or **Start + Back** | Open the in-game menu (the game pauses) |
| `F5` / `F7` | Save state / load state |
| `F6` / `Shift+F6` | Next / previous state slot (10 slots) |
| `Tab` (hold) | Fast forward |
| `Backspace` (hold) | Rewind (10 seconds by default) |
| `F1` | Pause |
| `F8` | Advance one frame |
| `F3` | Reset the game (in Practice: Reset Training) |
| `F2` | Show / hide hit boxes (only on your screen) |
| `F4` | Show the frame rate |
| `F9` | Switch the picture between the native renderer and the board's |
| `F10` | Switch the sound between the native driver and the board's |
| `F11` or `Alt+Enter` | Fullscreen |
| `F12` | Screenshot (saved in `screenshots\`) |
| `9` | Service coin |

Save states, rewind, pause and fast forward are switched off during online
games.

---

## The menus at a glance

| Main menu | What's there |
|---|---|
| **Play** | **Arcade**: the original game, untouched, **With Achievements** or **Without** (see [Guide 8](#guide-8-retroachievements)). **Plus**: the remix (see [Guide 3](#guide-3-plus-mode-and-the-new-moves)). **Plus Options**: tune Plus |
| **Play Online** | Host or join a game with up to 4 players (see [Guide 2](#guide-2-playing-online-with-friends)) |
| **Training** | Practice with health, lives and timer held (see [Guide 4](#guide-4-training-and-the-on-screen-displays)) |
| **Practice** | A training room: pick your fighter and the background, then work on combos against a training dummy (see [Guide 6](#guide-6-practice-a-training-room-for-combos)) |
| **High Scores** | The top three of each character, kept separately for Arcade and Plus |
| **Achievements** | Your RetroAchievements for Hook as a grid of badges, filtered by earned or not (see [Guide 8](#guide-8-retroachievements)) |
| **Replays** | Watch saved replays. Every game is recorded; save one from the in-game menu. While one plays, any key, button or the mouse brings up its controls (restart, skip 10 seconds, rewind, pause, next frame, fast forward), and **Play From Here** takes over the game at that moment. **Export for MAME** turns your arcade replays into files MAME can play (see the FAQ) |
| **Colors** | Make colour sets for each character (see [Guide 5](#guide-5-making-your-own-colours)) |
| **Settings** | **Video** (window scale 4x, 5x, 6x or 8x, fullscreen, integer scaling, smooth filter, scanlines, renderer, filter, widescreen, HUD at the edges, high-res HUD & text, menu style), **Audio & Music** (volume, menu music, latency, sound driver, music pack), **Arcade Switches** (lives, difficulty, coinage and free play, 2- or 4-player cabinet, autofire, no slowdown), **Controls**, **RetroAchievements** (log in, pop-up options), **Change ROM Set** |

Menus work with the keyboard, a controller or the mouse.

**Menu Style** (Settings → Video) changes how the menus look and sound:

- **Retro** (the default) uses the game's own look, read from your ROM set:
  - its 8x8 font in the HUD's colours;
  - the grey-and-beige frame from the character select's portraits, with the
    gold message box for page titles and achievement pop-ups;
  - the game's own title tune;
  - its cursor sound and two of its short effects for choosing and going back.
- **Modern** has its own fonts, glass cards with a glowing highlight, the pirate
  jig (or the title theme remix), and made-up menu sounds.

The moonlit night scene only shows while no ROM set is loaded. After that, the
menus play over the game's own stages. Text too long for its panel scrolls
slowly by itself, and achievement pop-ups end long text with "...". The full
text is on the Achievements page.

---

## Guides

### Guide 1: Your first game

1. From the title screen choose **Play → Arcade**.
2. Press **Coin** (`5`), then **Start** (`1`).
3. On the select screen, pick one of the five heroes: **Peter Pan**, **Rufio**,
   **Ace**, **Pockets** or **Thudbutt**. When you press the button to take a
   character, its colour sets appear. Left and right browse them, the button
   takes one, and Jump goes back.
4. A second player can join at any time by pressing their own Coin and Start.

**Free play:** Settings → Arcade Switches → **Coinage → Free Play**, and Start
alone joins.

**Four players:** set **Cabinet** to 4 players in Arcade Switches. Players 3
and 4 then join with their own Start buttons.

**The basics of Hook's fighting:**
- Tap **Attack** repeatedly for your combo; the last hit knocks the enemy down.
- **Jump**, then **Attack** for a jump attack; hold **Down** as you attack in
  the air for a downward strike.
- Walk into an enemy to **grab** them. **Attack** strikes them while held, and a
  **direction + Attack** throws them.
- Tap **toward** an enemy, then press **toward + Attack** while walking, to lunge.
- **Attack + Jump** together is your **Special Attack**. It clears the space
  around you but costs a little health when it hits, and you can't use it when
  your health is very low.
- Pick up weapons and food lying around; break barrels to find them.

### Guide 2: Playing online with friends

No server and no accounts are needed. One player hosts, and up to three friends
join. Everyone needs the same ROM set, so check that your check words match.

**Hosting**
1. **Play Online → Your Name**, then type a name.
2. **Host a Game.** You get a **game code** such as `K7QX2-M4RT9-VW3PZ`. Press `C`
   to copy it and send it to your friends.
3. If Windows asks about the firewall, choose **Allow**.
4. The lobby tells you whether your router opened a port automatically. Either way,
   carry on: friends can still get in with a join-back code (below).
5. Choose the **Cabinet** (2 or 4 players), the **Rules** (Arcade or Plus),
   **Plus Options** and **Arcade Switches**, then **Start the Game**.

**Joining**
1. **Play Online → Join with a Code**, then paste the code with `Ctrl+V`.
2. The lobby shows the host's check words in green if they match yours.

**If a friend can't connect**
1. After a few seconds, the friend's screen shows a **join-back code**.
2. They send it to the host. The host chooses **Add a Join-Back Code** and types
   it in.
3. Both sides now reach out to each other at once, which gets through most home
   routers without any port forwarding.

**If it still fails**
- The lobby explains why. Some internet providers share one public address
  between many customers, and some routers use "strict NAT". In both cases a
  different friend should try hosting.
- Or forward the host's port in your router (UDP **7845** by default). On the Play
  Online page, **Host Port** lets you pick a port your router may already allow:
  3074 (Xbox Live), 27015 (Steam), 7777, 25565 and others.

**Picture and sound settings online**
- Everyone needs this same release, and the same **Sound Driver** setting. If
  either differs, joining is refused with "has another version of Hook".
- The host's **Widescreen** and **No Slowdown** apply to everyone. Filters, the
  renderer, music packs and the Display options are each player's own.

**Lag**
- **Input Delay** set to **Auto** (the default) chooses the delay from everyone's
  ping when the game starts.
- The game uses rollback netcode: if a friend's input arrives late, the game
  quietly corrects itself. If you see stutters with four players on a poor
  connection, raise Input Delay by one.

> [!NOTE]
> A game code contains the host's public IP address. Share it only with people
> you'd give your IP address to. Hosting asks a public STUN server (Google's or
> Cloudflare's) for that address.

### Guide 3: Plus mode and the new moves

**Plus** is the same game with its rules remixed. It doesn't change the original
arcade code, so Plus games still save, rewind, replay and play online. High scores
are kept separately. Settings are in **Play → Plus Options**, and online the
host's apply to everyone.

| Option | Choices | Default |
|---|---|---|
| **Game Speed** | Normal, Turbo 1 (+12%), Turbo 2 (+25%), Turbo 3 (+50%). Music keeps its normal pitch and tempo | Turbo 1 |
| **Enemy Health** | 100%, 150%, 200%, 300% | 150% |
| **Enemy Damage** | 100%, 150%, 200%, 300% | 100% |
| **Enemy Haste** | Normal, Quick, Relentless | Quick |
| **Player Power** | 75%, 100%, 125%, 150% | 100% |
| **New Moves** | On / Off (the move set below) | On |
| **Stages** | The game's own, or **Boss Rush** (each stage's boss scene only) | The game's own |
| **Randomizer...** | Opens the randomizer's page (below) | Off |

#### The randomizer

The randomizer mixes up the adventure while keeping the stages as they were
made: where enemies come from, when and how many stay the game's own. Turn on
any of these in **Plus Options → Randomizer**:

| Option | What it does |
|---|---|
| **Randomizer** | **On** or **Off**. Off plays without the randomizer, and keeps the choices below and the seed for when you turn it back on |
| **Mix Up the Enemies** | Each group of pirates is made of other kinds |
| **Kinds in a Group** | How many different kinds make up one group: 1 to 3 at random, 1, up to 2 or up to 3 |
| **Mix Up Boss Helpers** | The pirates who join a boss fight are other kinds |
| **Mix Up Enemy Strength** | Each pirate is any of its kind's three strengths, not the one the game put there |
| **Mix Up Pick-Ups** | The food and treasure lying about are other things |
| **New Seed Each Game** | On: every game is a new adventure. Off: the seed below is kept |
| **Seed** | Seven letters and digits, like `K7Q2-XM9`. The same seed always makes the same adventure |

**Sharing an adventure.** A randomized game shows its seed as it starts, and in
the pause menu. To play it again, or play a friend's, open **Seed**, press
Enter and type it. Typing a seed turns the randomizer on, and turns **New Seed
Each Game** off so the seed is kept.
**Left/Right** on Seed picks a new one at random. Online, the host's seed is
used by everyone, and replays play back with the seed they were played with.

#### The new moves

Plus has a third button: **Attack**, **Jump** and **Super**.

**Combo routes.** Do your normal combo. On its last hit, before the knockdown,
hold a direction and keep pressing **Attack** to branch into one of three
three-hit routes:

| Hold | Route | What happens |
|---|---|---|
| **Forward** | **Rush** | A stepping thrust, a kick or a second blow, then a big finisher that throws the enemy across the screen and bowls over anyone in the way |
| **Up** | **Air** | A rising blow that carries the enemy up with you, hits that keep them airborne, then a slam into the floor. You drift forward with them |
| **Down** | **Ground** | A sweep, a hit on the fallen enemy, then one that lifts them back up |

- **Link routes** by changing direction between hits. The chain continues with a
  route you haven't used yet: for example rush, then ground, then air makes
  eleven hits after the combo. Once you're in the air, you finish the air route.
- An enemy can take at most ten hits while airborne or floored. Then they drop,
  and can't be hit until they're standing.
- You can press a moment early; the input is remembered for when the hit lands.
- Each hero has their own nine hits: Peter's dagger and high kicks, Rufio's knives
  and spinning heel, Ace's mace, Pockets's handsprings and somersaults, and
  Thudbutt's shoulder, headbutt and belly flop.

**Special Attacks, the Super Combo and the Hyper Combo**

| Input | Move | Cost |
|---|---|---|
| **Attack + Jump** | **Special Attack**, the character's own | 9 health when it hits. Never takes your last 3, and can't be started at 3 or less |
| **Forward + Attack + Jump** | **Roll**: the move a hero re-enters play with. It launches enemies, and works from standing or as a combo hit lands | Same as above |
| **Super** with the bar half full or more | **Super Combo**: each hero's own four-hit combo. The last hit throws everyone it reaches. Works from standing or as any hit lands. Enemies can still hit you out of it | Half the super bar, no health |
| **Super** with the bar full | **Hyper Combo**: eight hits for big damage, almost as much as the EX to an enemy near you. Nothing can stop it: the scene goes dark and your hero leaves shadows until it ends. The last hit knocks down, bosses too | The whole super bar, no health |
| **Hold Attack + Jump** with a full bar and more than 3 health | **EX Special Attack** | Empties the super bar |

**The super bar** (your hero's emblem on its left, an **S** on its right) sits just
under your panel and fills as your hits
land, twice as fast when your health is low. The notch in the middle is what a
Super Combo takes, and the emblem lights up when you have it. **READY** flashes over the bar when it's full, for the Hyper Combo or the EX. The **EX Special
Attack** throws everyone on screen outward and hurts them all, those near you twice as
much. Anyone it finishes is knocked out as they land.

### Guide 4: Training and the on-screen displays

**Training** (main menu) starts a game where your **health**, **lives** and the
**stage clock** are held (Infinite Health, Infinite Lives, Stop the Clock). No
scores or replays are kept. In the in-game menu's **Training & Display** page you
can switch any of those off, and turn on:

- **Untouchable**: enemy hits pass through you.
- **Training Dummies**: enemies can't be beaten, and the stage waits, so you can
  practise combos on the same group as long as you like.

Use Training's **Rules** setting to practise Arcade or Plus moves. Save states
(`F5`/`F7`, or the in-game menu's **Save States** page), rewind and frame advance
(`F8`) all work.

**Display** (in-game menu, in any game: Arcade, Plus, Training and online) adds
visual aids that never change the game. In Training they're on the same page as
the Training options. They show only on your own screen: online, each player sees
only what they turned on.

| Display | Shows |
|---|---|
| **Hit boxes** (`F2`) | Blue: where players can be hit. Green: where enemies can be hit. Red: active attacks. Flat boxes are floor footprints |
| **Enemy health** | The enemy you hit last: its face and a life bar under your part of the HUD, for five seconds after the hit |
| **Inputs** | Each player's stick and buttons as the game read them |
| **State names** | The game's internal name for what each character is doing, such as `P1_MOV` |

### Guide 5: Making your own colours

1. Main menu → **Colors**, then pick a **Character**.
2. **Colours** browses the existing sets: the game's own, six ready-made costumes
   for each hero, and your own. The costumes colour each piece of clothing by itself
   and leave the skin alone.
3. Choose a starting set, then **Make My Own From These**.
4. Choose a **Part**: the hair, the coat, the trousers, the boots and so on. It
   flashes white on the preview so you can see what you're changing. **All But Skin**
   changes everything else at once.
5. **Take It From** gives that part the colours it has in another set, so you can
   mix costumes. **Hue**, **Brightness** and **Saturation** change the whole part
   with its shading kept.
6. For full control, pick **One Shade** of the part and set its **Red**, **Green**
   and **Blue** (0 to 31, as the arcade board counts).
7. Give the set a **Name**. You can keep up to 8 sets per character, saved in
   `colors.cfg`. Sets from older versions still work.

In game, choose your colours right after your character on the select screen,
in any mode. When you continue or join a game already going, arrows appear beside
your face in the HUD: Left and Right change the colours, and the face shows them.
If you don't open them, you keep the colours you had (for the same character).
Your portraits, in the HUD and on the select screen, wear your colours too.
Two players can't wear the same colours on the same character. Colours work in
every mode, show up for your opponents online and are kept in replays, and they
never affect gameplay.

### Guide 6: Practice, a training room for combos

**Practice** (main menu) works like the training mode of a modern fighting game.
You face a **training dummy**: a pirate who stands still, never attacks and
can't be beaten, but reacts to every hit (he flinches, falls and can be
thrown). Practice always uses the **Plus** moves: the combo routes, the roll, the
Super and Hyper Combos and the EX Special Attack, so every fighter has a full
list of combos. Before you start, choose:

| Setting | Choices |
|---|---|
| **Fighter** | Any of the five |
| **Background** | Ten of the game's places: those with an open floor, no walls in the way |
| **Show Inputs** | Your last inputs down the left, with how many frames each was held |
| **Super Bar** | Normal, or kept full |

A count of 3, 2, 1 starts the session. Your health and lives are held, there's no timer, and the screen doesn't scroll, so
the stage never moves on. If the dummy is knocked out of reach or off the
screen, he's put back in front of you after a couple of seconds. **Reset Training** (`R`, Coin, `F3`, or the menu) puts you both back
where you started.

You and the dummy stay on one lane: Up and Down only choose moves, and never walk you
out of line.

**Combos.** In the in-game menu, press **Left/Right** on **Combo** to choose one.
Its inputs show on the right and light up as you do each part. It's judged
the way modern fighting games judge combos. A plain hit counts when you press
its button and an attack comes out, whichever jab the game picks. A special, a
route move, a roll, a Super or Hyper Combo or an EX Special Attack counts only when that move actually
comes out. Every hit then has to connect, and the dummy must not recover
between hits. Each step is timed from the one before; there's no clock of its
own. If a press comes too early for the game to take it, nothing happens and
you can press again. Each step that lands plays a note, higher each time, in the
demo too, so you can learn the rhythm by ear. A finished combo flashes **Combo!** with a chime, gets a check mark,
and the next combo you haven't landed yet comes up. If you drop it, it tells
you why and at which step: **Missed** (the hit didn't connect), **Too Late**
(the dummy recovered first) or **Wrong Button**. Check marks last for the session: they're
cleared when you leave Practice. A combo with a Super Combo, a Hyper Combo or an EX Special Attack in it gives
you as much of the super bar as it takes, again after you spend it; other combos leave the bar alone.
There are nine to eleven ready-made combos for each fighter: the arcade's own, and Plus's.

- **Demo the Combo:** the game counts down 3, 2, 1 with both fighters back at
  the start, then plays the combo for you.
- **Record a Combo:** do a combo of your own and it's saved as *My Combo 1*,
  *My Combo 2*… for that fighter. It saves after a short pause with no moves.
  Your combos can be demoed like the others, and **Delete This Combo** removes
  one.

### Guide 7: Widescreen, filters and music packs

**Widescreen.** Settings → Video → **Widescreen**: **16:10** or **16:9**. Each
stage shows more of its scene to the left and right. The arcade's 4:3 picture
stays as it was in the middle. Where a scene begins and ends, the scenery past the
arcade's edges was never drawn for it, so each scene's ends are laid out by hand from
the game's own tiles (and some new tiles in the same style): walls close off
streets, piers and decks end properly, rooms get their corners. The one change in
the middle: the last deck's crocodile clock tower is moved out to the picture's
right edge. Enemies that would have appeared in the new
side areas start further out, so they still walk in from off screen, and the
game's own invisible limits move out with the picture: when the screen stops for
a fight you can walk all of it, right up to the scenery's own walls, and pick up
what was dropped there.
**HUD at the Edges** moves the players' panels out to the corners. The change
applies from the next game you start. Your fullscreen or window shape decides how
it fits: use fullscreen on a wide monitor.

**Filters.** Settings → Video → **Filter**: **Sharp Edges** or **Soft Edges**
redraws the pixel art at 2×, 3× or 4× (**Filter Scale**, or **Auto** for your
window) with smoothed diagonals, using only the game's own colours. Each layer
is scaled separately, so sprites don't blur into the background.
**High-Res HUD & Text** does the same to the panels and writing alone, so they
read crisply while the rest keeps the arcade's pixels.

**Music packs.** Make a folder inside `packs\` beside `hook.exe`, one folder
per pack, then choose it in Settings → Audio & Music → **Music Pack**. Put `.wav`
files in it, named by the number of what they replace (in hexadecimal):

| File | Replaces |
|---|---|
| `tune_XX.wav` | Tune XX (the game's music) |
| `sfx_XX.wav` | Sound effect XX |
| `sample_XX.wav` | Voice or drum sample XX |

Or write a `pack.ini` in the folder to map files with other names and settings:

```ini
name = My Remaster
volume = 90
tune 02 = stage1.wav, loop 551250 4321800, volume 80
```

`loop A B` repeats a tune from sample frame A to B (at 44.1 kHz, 44100 frames are
one second). A `.wav` file's own loop points are used too, if it has them.
`volume` is in percent. Anything the pack doesn't have plays as the original,
sound for sound. `replace_volume` in `hook.ini` sets the level of all the pack's
sounds. Music packs need the **Native** sound driver.

### Guide 8: RetroAchievements

Hook has an achievement set on [RetroAchievements](https://retroachievements.org)
(89 achievements, made for the arcade game). You can earn them here in **casual
mode**. Recompilations like this one are allowed the existing sets in casual
mode only, so hardcore isn't offered.

1. Make an account at retroachievements.org if you don't have one.
2. **Settings → RetroAchievements**: type your user name and password, then
   **Log In**. The password is sent once and never kept; only the login token
   is stored, in `hook.ini`. **Log Out** forgets it.
3. **Play → Arcade → With Achievements.** The game is then played exactly as
   the arcade's, the way the set was made: 1 coin 1 credit, a 2-player cabinet,
   2 lives, normal difficulty, and no hit boxes, enemy health, autofire,
   widescreen or No Slowdown. Your own settings are kept for your other games.
   Save states and rewind still work (casual mode allows them).

Achievements are earned only in those games: not in **Without Achievements**,
Plus, Training, Practice, replays or online games. The set has no multiplayer
achievements, so it is offline only.

**Looking at them.** **Achievements** on the main menu, or in the pause menu
of any game: a grid of the set's badges (earned ones framed in gold, a green bar
on those you're partway through). Move over one to see its description, points
and when you earned it. **All / Earned / Not Earned** filter the grid (`Q`/`E`,
`LB`/`RB`, or click).

**Pop-ups.** Settings → RetroAchievements → **Pop-Up Options**: on or off, where
they show (six places), the style (**Classic**, **Compact** or **Badge Only**),
how long they stay, the unlock sound, and the small badges in a corner for a
challenge you're attempting or a count you're working on. **Show a Test
Pop-Up** shows one as you've set them (nothing is earned).

Until Hook Recompiled is registered with RetroAchievements, the site may list an
"Unknown Emulator" warning for it. It isn't an achievement: it's never counted,
and the game leaves it out of the grid.

---

## Troubleshooting and FAQ

<details>
<summary><b>"Holds only what the US/Japan version changes" or "missing ROMs"</b></summary>

A split `hooku.zip` or `hookj.zip` needs `hook.zip` in the same folder, because
that's where the rest of its files are. Otherwise your set is incomplete or
outdated: you need a complete, current MAME set. The message names exactly which
ROMs are missing.
</details>

<details>
<summary><b>Windows says "Windows protected your PC"</b></summary>

The program isn't code-signed. Click **More info → Run anyway**. If you'd rather
not, you can build it yourself from source.
</details>

<details>
<summary><b>The window opens and closes, or nothing happens</b></summary>

Make sure `SDL2.dll` and the `assets` folder are beside `hook.exe`; extract the
whole zip, don't run it from inside the zip. If it crashed, `hook_crash.txt` is
written beside the program. Please attach it to a bug report.
</details>

<details>
<summary><b>My controller isn't detected or the buttons are wrong</b></summary>

Controllers that Windows sees as Xbox-style (XInput) work out of the box. Others
may need Steam Input or a remapper such as DS4Windows. Connect controllers before
starting a game. Settings → Controls shows each player's controller by name;
there you can pick the keyboard or a controller for each player and rebind any button by
pressing it.
</details>

<details>
<summary><b>The sound crackles</b></summary>

Raise **Latency** in Settings → Audio & Music (the default is 60 ms).
</details>

<details>
<summary><b>The picture is blurry or the wrong size</b></summary>

Settings → Video: turn on **Integer Scaling** for sharp pixels, turn off
**Smooth Filter**, or change the **Window Scale**. `F11` toggles fullscreen.
</details>

<details>
<summary><b>My friend can't join my online game</b></summary>

See [If a friend can't connect](#guide-2-playing-online-with-friends): the
join-back code solves most cases. Also check that you both allowed the program
through the Windows firewall, and that your check words match.
</details>

<details>
<summary><b>Do my MAME save states or high scores carry over?</b></summary>

No. This port has its own save states, replays and high-score files. It does keep
the arcade game's own high-score tables between sessions, as MAME's hiscore plugin
does.
</details>

<details>
<summary><b>Can MAME play my replays?</b></summary>

Arcade ones, yes. In **Replays**, choose **Export for MAME**. Every arcade replay is
written to `replays\mame\` twice, with a `README.txt` that says how to use them:

- `NAME.lua` plays the game's inputs into MAME from power-on, with the DIP switches
  and high-score tables it started with, and pauses at the end. It works in any
  recent MAME: `mame hook -autoboot_script "C:\path\to\NAME.lua"`.
- `NAME.inp` is MAME's own input recording: copy it into MAME's `inp` folder and run
  `mame hook -playback NAME.inp`. It's in the format of MAME 0.289, which a later
  MAME could change, and it can't carry saved high scores.

Use the ROM set the game was played on (`hook`, `hooku` or `hookj`). Both play the
same game frame for frame, because the port runs the board exactly as MAME does.
Plus games and games with Widescreen or No Slowdown can't be exported (MAME runs
the game as it was), and MAME shows the
game's own colours instead of any you chose. MAME's replays don't play here.
</details>

<details>
<summary><b>Is this the same as playing in MAME?</b></summary>

The arcade mode is. With the native renderer and the native sound driver (the
defaults), and with the filters and High-Res HUD & Text, the game plays and looks
exactly as in MAME. It's been checked frame for frame against MAME over long runs
of all three versions, and the sound matches too. **Widescreen** and **No
Slowdown** change the game on purpose, so games played with them can't be
exported to MAME. What you gain is native performance, rollback netplay and the
extras above.
</details>

<details>
<summary><b>The picture or sound seems wrong</b></summary>

Press `F9` (picture) or `F10` (sound) to switch to the board's way, which imitates
the arcade's chips, as versions before 0.5.0 did. If that fixes it, please report it,
with where in the game it happened.
</details>

---

## Files the game keeps

Everything is stored beside `hook.exe`, so the folder is portable.

| File / folder | Contents |
|---|---|
| `hook.ini` | Settings, arcade switches, key bindings, the ROM path |
| `hook.hi` / `hook_plus.hi` | High scores (Arcade / Plus) |
| `colors.cfg` | Your colour sets |
| `practice.cfg` | Combos you recorded in Practice |
| `states\` | Save states |
| `replays\` | Saved replays (`replays\mame\`: those exported for MAME) |
| `screenshots\` | `F12` screenshots |
| `packs\` | Your music packs (see [Guide 7](#guide-7-widescreen-filters-and-music-packs)) |
| `art_cache.bin`, `title_music_cache.bin` | The title screen's pictures and music, built from your ROM set. Delete them to rebuild. **Don't share them**: they contain game data |
| `cache\ra\` | RetroAchievements badges, downloaded as they're needed |
| `hook_crash.txt` | Written only if the program crashes |

To start fresh, delete `hook.ini`.

---

## Building from source

Building takes three steps: translate the game's program from your ROM set into C,
add SDL2, then compile with CMake and Visual Studio. A first build takes a few
minutes.

### Prerequisites

| What | Version | Notes |
|---|---|---|
| **Windows** | 10 or 11, 64-bit | |
| **Visual Studio** | 2022 or 2026, any edition, or just the free **Build Tools for Visual Studio** | Install the **Desktop development with C++** workload. It brings the MSVC compiler, a Windows 10/11 SDK and a copy of CMake |
| **CMake** | 3.20 or newer | Already in Visual Studio's C++ workload (see the tip below), or install it from [cmake.org](https://cmake.org/download/) |
| **Python** | 3.10 or newer | Only the standard library is used, so nothing needs `pip install`. The Windows Python launcher `py` works in place of `python` |
| **SDL2 development package** | 2.32.x, the **VC** one | `SDL2-devel-2.32.x-VC.zip` from [SDL's releases](https://github.com/libsdl-org/SDL/releases). Not the plain `SDL2-2.32.x-win32-x64.zip`, which has no headers or import libraries |
| **Git** | any | To clone the repository |
| **Your ROM set** | `hook.zip`, and optionally `hooku.zip` / `hookj.zip` | The same sets the game uses: see [The ROM set you need](#the-rom-set-you-need) |

> [!TIP]
> **"cmake is not recognized"?** Visual Studio's copy of CMake is only on the PATH
> inside a **Developer PowerShell** or **Developer Command Prompt** (both in the
> Start menu). Run the commands below from one of those, or call CMake by its full
> path, for example
> `"C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"`
> (the folder depends on your edition and version).

### 1. Get the source

```powershell
git clone https://github.com/SageChaozu/hook-arcade-recomp.git
cd hook-arcade-recomp
```

### 2. Translate the game from your ROM set

```powershell
python tools/recompile.py --rom C:\path\to\hook.zip   # World: writes src/main and src/sound
python tools/recompile.py --rom C:\path\to\hooku.zip  # optional: the US version (src/mainu)
python tools/recompile.py --rom C:\path\to\hookj.zip  # optional: the Japanese version (src/mainj, src/soundj)
```

- Each run takes a few seconds and ends with a summary such as
  `[main] 44708 instructions, 1578 units ... wrote 9 files`. A handful of
  instructions "left to the interpreter" is normal: the game runs those through
  the built-in CPU interpreter.
- **`hook.zip` is required**: the build stops if `src/main` or `src/sound` is
  empty. The US and Japanese versions are optional. Without them those versions
  still play, but through the interpreter, which is slower (still far faster than
  the arcade).
- A split `hooku.zip` or `hookj.zip` needs `hook.zip` in the same folder, just as
  the game does.
- The version is worked out from the file. `--set hook|hooku|hookj` forces it,
  and `--check` analyses the program without writing anything.
- Run it again whenever you update the source: the build uses whatever is in
  `src/`.

### 3. Add SDL2

Unzip `SDL2-devel-2.32.x-VC.zip` and **rename** the folder inside it
(`SDL2-2.32.x`) to `sdl2`, so that it sits at `build\downloads\sdl2` in the
repository:

```
build\downloads\sdl2\cmake\       <- CMake looks for this folder
build\downloads\sdl2\include\
build\downloads\sdl2\lib\x64\
```

SDL2 elsewhere? Pass `-DSDL2_DIR=C:\path\to\SDL2-2.32.x\cmake` to the configure
command below instead.

### 4. Configure and build

```powershell
cmake -S . -B build/msvc                       # add -G "Visual Studio 18 2026" or "Visual Studio 17 2022" to choose
cmake --build build/msvc --config Release      # -> build/bin/hook.exe
```

- With no `-G`, CMake picks the newest Visual Studio it finds. To change the
  generator later, delete the build folder (`build/msvc`) and configure again.
- Whatever the build folder, the programs always land in **`build\bin\`**, with
  `SDL2.dll` and the `assets` folder copied beside them, so `build\bin\hook.exe`
  runs as it is. The C runtime is linked in statically, so players don't need the
  Visual C++ Redistributable.
- The build also makes `hook_console.exe` (the same game with a console, used by
  the tests), `net_test.exe` and `cpu_diff.exe`.
- You may see a few compiler warnings from the translated code in `src/`. They
  are expected. Only errors stop the build.

### 5. Run the tests (optional)

The tests need the ROM set, so give CMake its path when configuring:

```powershell
cmake -S . -B build/msvc -DHOOK_ROM=C:/path/to/hook.zip
cmake --build build/msvc --config Release
cd build/msvc
ctest -C Release -LE long -j 4                 # the quick tests: a few minutes
ctest -C Release -j 9                          # everything, with the long play-through loops
```

The quick tests check the CPU translation against the interpreter, boot the game
headless, and check the native renderer and the native sound driver against the
board's: every pixel, and every write to the sound chips. They also play online
games between local copies, with and without Widescreen and No Slowdown. The long loop tests play each version found beside
`hook.zip` (`hooku.zip`, `hookj.zip`) for about 14 minutes; `-DHOOK_ROM_US=...`
and `-DHOOK_ROM_JP=...` point at them elsewhere.

### 6. Package a release (optional)

```powershell
pwsh tools/make_release.ps1                    # -> dist/Hook-<version>-win64.zip
```

This zips `hook.exe`, `SDL2.dll`, `assets` and the licence files.

> [!WARNING]
> `hook.exe` contains the game's program, translated from the ROM set it was built
> with. The repository holds no game code, but a built `hook.exe` does. Whether you
> may share one is for you to decide.

The translated code in `src/` is made from your ROM set and is never committed.
How the recompiler, the board model, Plus and netplay work, and how everything
is verified against MAME, is in **[docs/TECHNICAL.md](docs/TECHNICAL.md)**. The
native layers are in `runtime/native/`: `nv_video.c` (the renderer), `ns_sound.c`
(the sound driver), `ns_replace.c` (music packs) and `ng_wide.c` (widescreen),
each with notes on how it works. The scenes' ends in widescreen are laid out in
`tools/edges/scene_NN.json` and turned into `ng_edges_data.c` by `tools/edges.py`
(which also previews them).

---

## Legal and credits

- *Hook* the arcade game is © 1992 Irem. *Hook* the film, its characters and its
  names belong to their respective owners. This is a free, non-commercial fan
  project, **not affiliated with or endorsed by** Irem or the film's rights holders.
- This repository contains **only original code and tools**. It holds **no ROMs,
  no game graphics, music or sound, and none of the game's code or data**. The game's
  program is translated, and its graphics and sound are read, from **your own ROM
  set** on your own machine. The native sound driver is new C code written to do
  what the arcade's sound program does. It reads all of its music and sound data
  from your ROM set.
- The project's own code is released under the [MIT License](LICENSE): you're free
  to play, share, modify and build on it.
- Please don't open issues asking for ROMs or links to them, and don't share
  `art_cache.bin`, `title_music_cache.bin`, `game_sound_cache.bin`, or the
  generated `src/` folder.
- The board and CPU model follow MAME's source (BSD-3-Clause). Sound uses Aaron
  Giles's ymfm (BSD-3-Clause), and the window, input and audio use SDL2 (zlib).
  The menus use fonts under the SIL Open Font License. Full details are in
  [NOTICES.md](NOTICES.md).
- The title screen's drawn night scene, the menus and the pirate jig are original
  to this project.
