HOOK RECOMPILED
===============

A native Windows port of Hook (Irem, 1992), made by translating the arcade
program to C. You need your own MAME ROM set: hook.zip (World).

FIRST RUN
  Start hook.exe. It looks for hook.zip beside the program and in your
  Downloads, Desktop and Documents; if it can't find it, a file browser opens
  by itself: pick hook.zip (or any file in a folder of its unzipped ROMs). You
  can also drop hook.zip on the window. It is remembered for next time. It shows the set's name and three CHECK WORDS: friends you play
  online with must see the same words.

PLAYING ONLINE (no server, no accounts)
  Host: PLAY ONLINE > HOST A GAME, then send friends the GAME CODE (C copies it).
  Join: PLAY ONLINE > JOIN WITH A GAME CODE, paste it (Ctrl+V).
  Can't connect? The joiner's screen shows a JOIN-BACK CODE: the host chooses
  ADD A FRIEND'S JOIN-BACK CODE and types it in. That opens the way through most
  routers without forwarding ports. Otherwise the host's lobby says which UDP
  port to forward. Up to 4 players (the host sets the cabinet to 2 or 4).

CONTROLS            Player 1        Player 2        Gamepad
  Move              arrows          I J K L         d-pad / left stick
  Attack            Z               U               A / X
  Jump              X               O               B / Y
  Start / coin      1 / 5           2 / 6           Start / Back
  Players 3 and 4: keypad and 3/7, 4/8 (bindable in the menu).

HOTKEYS
  Esc, pad Guide or menu (the game pauses): states, replays, video, audio,
  Start+Back        game settings, controls, reset, quit. The mouse works too.
  F5 / F7 / F6      save state / load state / next slot
  Tab (hold)        fast forward        Backspace (hold)  rewind
  P / F8            pause / one frame   F3                reset
  F11, Alt+Enter    fullscreen          F12               screenshot
  F2 (hold)         test mode           9                 service coin

THE TITLE SCREEN
  The first time the menu opens it takes its pictures and its music from
  your ROM set (a minute or so, while you look around), and keeps them in
  art_cache.bin and title_music_cache.bin. The music, "Title Theme", is a
  new piece inspired by the stage 1 boss tune, played by the game's own
  sound chips with the game's own instruments (and chickens);
  SETTINGS > AUDIO & MUSIC can switch it to an original pirate jig or turn
  it off. Keep the assets folder
  beside hook.exe (the menus' fonts).

FILES (beside the program)
  hook.ini          settings, DIP switches, key bindings
  hook.hi           the high score tables
  states\           save states          replays\         saved replays
  screenshots\      F12 pictures         hook_crash.txt   written on a crash

Every game is recorded from the reset; REPLAYS in the menu saves it or plays
one back.
