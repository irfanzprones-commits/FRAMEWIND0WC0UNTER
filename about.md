# GDFWR - Frame Window Recorder

Records a run, **proves it by replay**, and measures the **frame window** of every click: how many ticks earlier or later each press and each release could have happened without dying.

- **Record** in Practice Mode with checkpoints. The mod keeps every segment and builds the *final run* of the attempt that completed the level.
- **Analyze** is one process. It replays your **unchanged** macro with the game's own engine several times and **proves** that the replay repeats itself and (by default) equals a real playback of the macro tick for tick; if not, nothing is measured and the first difference is reported. Then it moves **each press and each release**, together with the next click of the same player so that the time between them stays what you played (the setting "Which clicks move when one is measured": `strict` moves the one click alone, as 0.4.0 did), runs the game for every shift, and reports for each click a **window** with a status (exact, at least, unknown, unstable, dead) and what ended each side of it. Windows can have gaps. In the cube, UFO, ball, spider and swing modes a release does nothing, so only the **press** of such a click is measured, on its own, and the release is left out and not counted (the setting "Taps: count presses only"). A window file (`.json` and `.csv`) is written next to the recording. The headline is the **raw** window (presses that act at once); the **effective** window (early presses that wait in the input buffer included) is shown beside it.
- **Replay** plays the macro in the level so you can watch whether it passes. It works as soon as a macro exists; after an analysis it also shows a ring with the window at every action, bucket counters on the left and a precision readout.
- **File panel**: Save, Save As, Load, Import and Export (GDR2).

Open the panel from the pause menu (GDFWR button) or with `Ctrl+Shift+G`.
