HOOK RECOMPILED
===============

A native Windows port of Hook (Irem, 1992), made by translating the arcade
program to C. You need your own MAME ROM set: hook.zip (World).

FIRST RUN
  Start hook.exe and drop hook.zip on its window (it is copied beside the
  program), or put hook.zip beside hook.exe.

CONTROLS            Player 1        Player 2        Gamepad
  Move              arrows          I J K L         d-pad / left stick
  Attack            Z               U               A / X
  Jump              X               O               B / Y
  Start / coin      1 / 5           2 / 6           Start / Back
  Players 3 and 4: keypad and 3/7, 4/8 (bindable in the menu).

HOTKEYS
  Esc / pad Guide   menu (states, replays, video, audio, game settings,
                    controls, reset, quit)
  F5 / F7 / F6      save state / load state / next slot
  Tab (hold)        fast forward        Backspace (hold)  rewind
  P / F8            pause / one frame   F3                reset
  F11, Alt+Enter    fullscreen          F12               screenshot
  F2 (hold)         test mode           9                 service coin

FILES (beside the program)
  hook.ini          settings, DIP switches, key bindings
  hook.hi           the high score tables
  states\           save states          replays\         saved replays
  screenshots\      F12 pictures         hook_crash.txt   written on a crash

Every game is recorded from the reset; REPLAYS in the menu saves it or plays
one back.
