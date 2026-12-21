# Save and restore on the Astro City Mini

VF2 and Daytona share an original pause screen drawn with their existing
compositor. Stock launcher assets are unnecessary for the pause screen.

Press **COIN + START**
together to pause. Release both buttons before navigating. The stick moves
the selection, the left action column confirms and the middle column goes
back. Continue, Save Game, Load Game, Restart and Return to Menu are available.
The pause screen confirms overwrites, loads, restarts and returns to the menu.
Loading an empty slot stays inside the pause screen.

For the stick art, use **“COIN + START: pause menu”** on both title cards.
Replace the earlier two-second exit hint when the matching builds ship.

The pause boundary stops guest ticks. The detached sound worker reaches a
quiescent point after its queued ticks, and ALSA drops its device queue.
Continuing prepares ALSA and re-anchors the frame clock. The last drawn game
frame is presented and sampled before the pause overlay draws. The stock
menu receives a landscape 160 × 120 thumbnail.

The runtime writes a synced PNG and checkpoint under the title's verified
USB savedata directory. It publishes the PNG before the BIN and preserves a
recovery copy of any old PNG until the transaction completes. While the game
or stock menu is stopped, recovery restores the previous pair if the new BIN
was never published. The stock menu's SaveData 1 and 2 pass through the
existing dispatcher and launcher as resume slots 0 and 1.

Load and Restart request a supervised relaunch after the existing guards
restore the cabinet state. A rejected checkpoint takes the supported
New Game fallback once. These operations use the same detached sound state
as cold slot launch.

The two title binaries, launcher, supervisor and shared shell helpers must
ship together. Qualify both titles on ARM before changing the stick. Check
both slot round trips, interrupted publication, both rows of panel input,
and the old quick Coin, START and volume behavior. On the cabinet record
peak and current RSS before pause, on first paint, during save/load and
after close. Compare fixed simulation cadence and presentation timing
with the closed-menu baseline. The offline renderer fixture cannot measure
Mali allocations, the real LCD, or speaker behavior.
