HOOK RECOMPILED
===============

Irem's 1992 arcade game Hook, translated to run natively on Windows, with
online play for up to 4, a remixed Plus mode, training tools and a colour editor.

NEW IN 0.7.0: WIDESCREEN AND PRACTICE FIXES. In widescreen, enemies come in
from outside the picture instead of popping up in it, and when the screen
stops for a fight (bosses too) you can walk all of it: no more invisible wall
in front of that health item. Practice's displays fit the wide picture.
The EX Special Attack's effects go right across it.
PLUS COMBOS come out when you press them again: since 0.6.2 some presses were
taken late or lost, in any picture shape.
PRACTICE is always with the Plus moves, so every hero has nine to eleven combos
to try. It starts with a count of 3, 2, 1, keeps both fighters on one lane, and
plays a note for each step of a combo that lands. Only the backgrounds with an
open floor are offered.
THE SUPER BUTTON (Plus; it was "Special") does two new moves. With half the
super bar, your SUPER COMBO: four hits. With all of it, your HYPER COMBO: eight
hits for big damage that nothing can stop, with shadows behind you. The last hit knocks everyone
down, bosses too. Neither takes
any health. The Special Attack is ATTACK + JUMP; hold them with a full
bar for the EX SPECIAL ATTACK, with new effects. The
bar has your hero's emblem and an S, and READY flashes over it when it is
full.
PLUS MOVES are redrawn: every combo route hit is a proper strike for its fighter,
and the air combos go forward.
PLAYER COLORS are new: six costumes for each hero that colour coat, trousers, boots
and hat separately and leave the skin alone. Pockets has his own brown skin in all of his. In COLORS you can mix parts from
different sets and change each part by itself. Your old sets still work.
ENEMY HEALTH shows every enemy's face, and your name no longer comes up over
the score each time you come in.
Replays from older versions play back as they were played.

NEW IN 0.6.3: OLD REPLAYS PLAY BACK RIGHT. Plus replays with the extra moves
made before 0.6.2 play back exactly as they were played again, freeze and
all, so you can watch where a game froze. Take one over with PLAY FROM HERE
and the game plays on with the fix.

NEW IN 0.6.2: PLUS MODE NO LONGER FREEZES. With the extra moves on, the game
could stop dead, often with an enemy in the wrong colours (the stage 3 bosses
most of all). Fixed on all three ROM sets.
REPLAY CONTROLS: while watching a replay, press any key, button or the mouse
for a bar with restart, back/forward 10 seconds, rewind, pause, next frame,
fast forward and stop, and a bar of the whole game to click on. It hides by
itself. PLAY FROM HERE takes over the game at that moment and plays on; the
whole game saves as one replay.
Replays now play back exactly as they were played.

NEW IN 0.6.1: MENU STYLE (SETTINGS > VIDEO). RETRO, the new default, dresses
the menus in the arcade game's own font, frames and stage backgrounds, with
the game's own sounds and title tune, all taken from your ROM set. MODERN
has glass cards and a glowing pointer. Achievement pop-ups follow the style,
are wider and end long text with "..." instead of squeezing it. Long panels
scroll by themselves. Window scale is now 4x, 5x, 6x or 8x. Alt+Enter
switches full screen on every screen.

NEW IN 0.6.0: RetroAchievements (casual mode). Log in under SETTINGS >
RETROACHIEVEMENTS, then PLAY > ARCADE > WITH ACHIEVEMENTS: the arcade game as
the set was made for it. ACHIEVEMENTS on the main menu and in the pause menu
shows your badges; SETTINGS > RETROACHIEVEMENTS > POP-UP OPTIONS sets how
unlocks look. Offline Arcade games only; your password is never stored.
Also: the menus switch to widescreen as soon as you choose it, and the big
portrait on the select screen shows the colours you picked.

NEW IN 0.5.1: in widescreen, every scene's start and end is drawn by hand
from the game's own tiles (walls, pier ends, room corners) instead of showing
scenery that was never meant to be seen.

NEW IN 0.5.0: the picture and the sound are made natively instead of by
imitating the arcade's chips (the chips' way stays: F9 picture, F10 sound):
  - VIDEO > FILTER and HIGH-RES HUD & TEXT: smooth or sharp edges at higher resolution.
  - VIDEO > WIDESCREEN: 16:10 or 16:9, the HUD spread to the edges.
  - AUDIO > MUSIC PACK: your own music and sounds from packs\ beside hook.exe.
  - ARCADE SWITCHES > NO SLOWDOWN: no slowdown with many enemies on screen.
  - Pause menu > DISPLAY: hit boxes, enemy health, inputs, state names, on your
    screen only (online too).
Online, everyone needs this same release and the same AUDIO > SOUND DRIVER
(joining is refused otherwise); the host's Widescreen and No Slowdown apply to all.

NO GAME FILES ARE INCLUDED. You need your own MAME ROM set: hook.zip (World),
hooku.zip (US) or hookj.zip (Japan; these two need hook.zip in the same folder).

The full guide (controls, online play, Plus moves, troubleshooting) is the
README on the project's GitHub page.

FIRST RUN
  1. Keep every file in this folder together (hook.exe, SDL2.dll, assets\).
  2. Start hook.exe. If SmartScreen warns you: More info > Run anyway.
  3. It looks for hook.zip beside the program, in rom\ or roms\, and in your
     Downloads, Desktop and Documents. If none is found a file browser opens;
     you can also drop hook.zip on the window. It is remembered.
  4. The first time, the title screen's pictures and music are built from your
     ROM set (about half a minute, in the background).
  5. PLAY > ARCADE for the original game, PLAY > PLUS for the remix.
     Coin then Start (keys 5 then 1; pad Back then Start).
     PLAY > PLUS OPTIONS > RANDOMIZER mixes up the enemies and the pick-ups. A randomized game shows its seed (also in the
     pause menu); type it under Seed there to play the same adventure again.
     PRACTICE (main menu) is a training room: a dummy that never fights back, ready-made
     combos for each fighter that light up as you land them, demos, and your own recorded
     combos (see Guide 6 in the README).

CONTROLS            Player 1     Player 2     Player 3     Controller
  Move              arrows       I J K L      keypad 8456  d-pad / left stick
  Attack            Z            U            keypad 7     A (or X)
  Jump              X            O            keypad 9     B
  Super (Plus)      C            P            keypad +     Y, LB or RB
  Start / coin      1 / 5        2 / 6        3 / 7        Start / Back
  Player 4: Start 4, coin 8; use a controller or bind keys in SETTINGS > CONTROLS.
  SETTINGS > CONTROLS: choose a player, then a button, and press the new key
  or controller button. Left clears the key, Right the controller button.
  Each player uses the keyboard OR one controller. Left/Right on a player
  picks which (the menus always work from the keyboard and any controller).
  "Open the Menu", "Save State" and "Load State" can be bound to an extra key or
  controller button (F5/F7 always work too). The menus always use
  the arrows/D-pad, Enter/A and Esc/B, so a binding can't lock you out.
  Attack + Jump together: your Special Attack. Plus: hold them with a full super
  bar for the EX Special Attack. Super: your Super Combo for half the
  bar (four hits), or your Hyper Combo for a full one (eight).

HOTKEYS
  Esc, pad Guide,   in-game menu (pauses)
  or Start+Back
  F5 / F7 / F6      save state / load state / next slot
  Tab (hold)        fast forward        Backspace (hold)  rewind
  F1 / F8           pause / one frame   F3                reset
  F2                hit boxes           F4                frame rate
  F11, Alt+Enter    fullscreen          F12               screenshot
  9                 service coin
  (States, rewind, pause and fast forward are off in online games.)

REPLAYS IN MAME
  REPLAYS > EXPORT FOR MAME writes your arcade replays to replays\mame\ as
  MAME input recordings (.inp, MAME 0.289's format) and Lua scripts (.lua,
  any recent MAME). Its README.txt says how to play them. Not Plus games.

PLAYING ONLINE (no server, no accounts)
  Host: PLAY ONLINE > HOST A GAME, send friends the GAME CODE (C copies it).
  Join: PLAY ONLINE > JOIN WITH A CODE, paste it (Ctrl+V).
  Everyone needs the same ROM set: the CHECK WORDS on screen must match.
  Can't connect? The joiner's screen shows a JOIN-BACK CODE after a few
  seconds: the host chooses ADD A JOIN-BACK CODE and types it in. Otherwise
  forward UDP port 7845 (or pick another under HOST PORT).
  A game code contains your IP address: share it only with friends.

FILES (beside the program)
  hook.ini          settings, switches, keys     colors.cfg   your colour sets
  hook.hi           high scores (hook_plus.hi for Plus)
  states\  replays\  screenshots\                hook_crash.txt  on a crash
  art_cache.bin, title_music_cache.bin: made from your ROM set. Don't share them.

Not affiliated with or endorsed by Irem or the rights holders of Hook.
Licence: MIT (LICENSE.txt). Third-party licences: NOTICES.txt.
