# UI textures (resources/)

Source: `tools/gen_ui_textures.py` (Pillow). Files are 4x (UHD): Geode takes each file in `mod.json` -> `resources.sprites` as the UHD picture and makes
the `-hd` and low versions itself, so a texture is always (pixels / 4) points big in the game. Sprite names get the mod id in front:
`btn_play.png` -> `clirfan.gdfwr/btn_play.png` (`"btn_play.png"_spr`, or `skin::tex("btn_play")`).

<<<<<<< HEAD
Only the textures the code asks for are bundled (60 + the two ring pictures). To use another one: copy it from the generator output into `resources/`,
=======
Only the textures the code asks for are bundled (52 + the two ring pictures). To use another one: copy it from the generator output into `resources/`,
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
add it to `mod.json` and ask for it through `src/ui/Skin.hpp`.

## Nine-slice (geode::NineSlice, Geode 6)
`NineSlice` takes insets as {top, right, bottom, left} in POINTS and no centre rect (CCScale9Sprite's `capInsets` is not used). The table is in source pixels
(left / top / right / bottom); `Skin.hpp` divides by 4. A slice smaller than its insets would crop its corners, so `skin::fit()` makes it as large as
the insets need and scales the whole node down (the corners keep their shape).

| texture | size px | insets px (L/T/R/B) | used by |
|---|---|---|---|
| hud_panel | 512x320 | 56/56/56/64 | panel, click editor, pitch popup, result and choice popups |
| hud_panel_small | 256x192 | 44/44/44/52 | progress popup |
| hud_inset | 512x192 | 40/40/40/40 | the status lines of the panel |
| hud_chip, hud_chip_active | 256x96 | 40/40/40/40 | panel rows, replay counters |
| hud_rec_pill | 256x96 | 40/40/40/40 | REC text |
| btn_wide, _on, _off | 384x128 | 56/48/56/52 | text buttons |
| hud_progress_track, hud_progress_fill | 256x40 | **20/19/20/19** (README: 20/20/20/20) | analysis bar |

The progress insets differ from the README on purpose: 20 + 20 on a 40 px bar leaves a vertical centre of 0 px, which cannot be stretched. With 19 + 19 the
2 px centre keeps the bar a bar at any height. (`hud_slider_track` has the same problem; it is not used.)

hud_panel: the bottom 64 px are border (y 294-303) + hard shadow (304-311) + clear, so the shadow is never stretched. What the border leaves free inside
(measured): 5 / 5.5 / 5 / 6.75 pt (L/T/R/B), `skin::kPad*`. Controls near an edge are placed with these (close button, row of buttons at the bottom).

## States
| button | normal | Off (grey) | On (lit) |
|---|---|---|---|
| Record | Record | cannot start | recording is active (the button stays lit although it is disabled) |
<<<<<<< HEAD
| Stop, Save, Save As, Load, Recordings, Import, Export, Edit clicks, Ring pitch | as is | `reasonFor()` is not empty | - |
| Pathfinder | - | always (placeholder) | - |
| Remove, Verify (Edit clicks) | as is | nothing to remove / the click is not edited | - |
=======
| Stop, Save, Save As, Load, Import, Export, Edit clicks, Ring pitch | as is | `reasonFor()` is not empty | - |
>>>>>>> 472abbead152992d02dd4bf3f8c6cf47e6f55820
| Pause Rec / Resume Rec / Continue Rec | pause icon (recording) | `reasonFor()` is not empty | recording is paused or armed (play icon) |
| Analyze / Analyze again | as is | `reasonFor()` is not empty | an analysis is running |
| Replay | as is | `reasonFor()` is not empty | a replay is running |

Off never disables the tap: pressing an Off button still shows the reason (Part 8, 8.3). `_on` pictures exist for analyze, eye, pause, pitch, play, record, replay, settings.

## Not used (yet)
badge_*, base_*, icon_*, hud_tooltip, hud_toggle_*, hud_checkbox_*, hud_slider_*, hud_scroll_*, hud_header, hud_divider: the mod has no toggles, sliders,
tooltips or scroll bars of its own (its settings are in Geode's settings window). They are in the generator output, not in resources/.
