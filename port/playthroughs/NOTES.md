# Playthrough notes

What the player noted while recording each session, in their words, with
an ID that commits can name. A note stays here once fixed, with the commit
that fixed it, so that a replay of its session can check it again.

Status is one of: open; fixed in a commit; or not a port defect, with the
reason (when ares or the N64 shows the same).

## Session 01: opening and menus

Recorded in `01-opening-and-menus.txt` and `01b-options.txt`.

| ID   | Note                                                                       | Status |
|------|----------------------------------------------------------------------------|--------|
| 01-1 | The lines coming from Luigi's head in the intro look black instead of white | fixed in 436d02d9 |
| 01-2 | Peach's gem has a black diamond shape around it                            | fixed in 2d139a7e |
| 01-3 | There's clipping around the logo while the club is spinning                | not a port defect: the club spins through the logo's depth, and ares draws it the same, its head across MARIO and its shaft behind the O (port frames 2615 and 2635 against ares's 2620 and 2640, at 1x and 6x); the frames differ only in edge pixels that the VI blends |
| 01-4 | Occasionally garbage will appear on the black background between menu transitions | fixed in dcdb9346 |
| 01-5 | Game crashes when "Erase Data" is selected                                 | fixed in 3e140be2; replaying the session also needed ccaca2cb, 9077ca20 and 22005384 |

## Session 02: first holes

Recorded in `02-first-holes.txt`.

| ID   | Note                                                                       | Status |
|------|----------------------------------------------------------------------------|--------|
| 02-1 | Cracks in the tiles in the hole preview                                    | open; where the course's finer tiles meet coarser ones, a corner of the fine ones lies up to 0.7 pixels off the coarse edge, leaving a sliver that nothing draws. The RDP's anti-aliasing draws every pixel that any coverage sample reaches, and its VI blends the partly covered ones, so the N64 hides it; the port, drawing pixel centers, shows it at 1x as ares's RDP does but upscaled as a line. Widening each triangle to its samples' reach closed it, but drew depth seams across characters and notched their outlines without the VI's blend |
| 02-2 | Hole disappears when zoom into flag occurs                                 | fixed in 75b0d3e7; the game fills only the preview's box of the depth image, and the port cleared all of it to the nearest depth, so the course outside the box failed its depth test |
| 02-3 | Course does not redraw when turning to aim                                 | fixed in dcfe4599; the game clears the frozen frame's depth by filling it as a color image, which the RDP never counted as a depth clear |
| 02-4 | Black circular shadows overlapping preview line when moving camera with C buttons | fixed in 3085c40e; they were the ball's shadow and sprite rectangles, drawn as columns once their edges wrapped |
| 02-5 | Preview line is solid instead of dashed                                    | not a port defect: ares's RDP draws the same dashes; its VI anti-aliases the partly covered stretches to near nothing, and the port renders without coverage or the VI's filter |
| 02-6 | Yardage text seems to clip/wrap improperly                                 | fixed in ded9ce3b; upscaled, a glyph's first row of target pixels took the texel before its edge, a sliver of the glyph above it in the font |
| 02-7 | Gleam off ball while flying looks black                                    | fixed in 3085c40e; it was the ball's shadow, a dark column beside the ball once the rectangle's edges wrapped |
| 02-8 | When zoomed in on cup during putting, unnatural green block appears from below it | fixed in a24b5bdf |

Every note from sessions 01 and 02 was seen again in sessions 03 to 11.
Sessions 05, 06, 08 and 11 brought no new notes.

## Session 03: shot controls

Recorded in `03-shot-controls.txt`.

| ID   | Note                                                                       | Status |
|------|----------------------------------------------------------------------------|--------|
| 03-1 | "PIKA" text appears in the ball's spot when the ball falls into the cup, blue and red or blue and gold by turns | fixed in 5031b66a; the game draws "PIKA" about the ball without G_ZBUFFER but at the primitive's depth, which the cup's wall hides on the N64, and the port tested a triangle's depth only under G_ZBUFFER |
| 03-2 | When raining, the rain occasionally covers the entire screen, which is distracting and unlike the real game | fixed in 3085c40e; the landed drops are texture rectangles, and those projected far off screen wrapped their edges, so the port drew them over the whole screen as a pattern of drops |

## Session 04: pause menu

Recorded in `04-pause-menu.txt`.

| ID   | Note                                                                       | Status |
|------|----------------------------------------------------------------------------|--------|
| 04-1 | Trees on hole 1 appear to alias into other trees                           | fixed in 896ba4cc; the aiming view copies a saved frame, which the port read back at 320x240 and drew in 6-pixel blocks; it now copies between targets at scale |

## Session 07: Mini-Golf

Recorded in `07-mini-golf.txt`.

| ID   | Note                                                                       | Status |
|------|----------------------------------------------------------------------------|--------|
| 07-1 | Walls appear enlarged on the Mini-Golf course                              | fixed in ba04f02b; the game restores a saved frame's depth by copying it into the depth buffer in copy mode, which the port copied only as color, so the walls drew over the scene; it now draws the copy into the depth target at scale |

## Session 09: Get Character against Luigi

Recorded in `09-get-character.txt`.

| ID   | Note                                                                       | Status |
|------|----------------------------------------------------------------------------|--------|
| 09-1 | Luigi's button triangles are surrounded by black                           | fixed in 2d139a7e |

## Session 10: Toad Highlands tournament

Recorded in `10-toad-tournament.txt`.

| ID   | Note                                                                       | Status |
|------|----------------------------------------------------------------------------|--------|
| 10-1 | Froze briefly at the scorecard between hole 9 and hole 10                  | open; not seen in replays, headless or windowed, with the save and a recording on the SSD: the save there (frame 12451) takes about 3 ms, as at 11 other holes, and no game frame waits more than 3 retraces, nor any retrace more than 12 ms on the RTX 4070; play in a window now logs each stall with its game frame (see `port/README.md`) |
| 10-2 | A blue background appears around the spinning Toad trophy                  | fixed in a24b5bdf |

## Session 22: baseline

Recorded in `22-baseline.txt`.

| ID   | Note                                                                       | Status |
|------|----------------------------------------------------------------------------|--------|
| 22-1 | On course select, the course island is invisible: only the water and the UI show | fixed; the game draws the icons at the primitive's depth 0x7FFF, past G_MAXZ * 32, which the port put just past the GPU's far plane, so the GPU clipped them |
| 22-2 | Upscaled, a faint line crosses the course select's island where its two texture strips meet | open; at 6x (1440p), both before and after the change to any height; each strip's filtering stops at its own edge |

## Session 23: widescreen

Recorded in `23-widescreen.txt`, at 16:9.

| ID   | Note                                                                       | Status |
|------|----------------------------------------------------------------------------|--------|
| 23-1 | In free camera mode, the black bars at the top and bottom cover only the 4:3 part | fixed; the game draws them as rectangles without a texture from within its border, which now fill the margins too |
| 23-2 | In free camera mode, a character icon shows past the right edge of the 4:3 screen | fixed; on a wide screen, 2D rectangles keep to the game's scissor, so what lies past the N64's screen stays hidden |
| 23-3 | The scorecard glitches on the right side of the screen at the end           | fixed; the distant scenery's repeating strips reached into the margins by any repeating texture, the scorecard's too; the game now tags the scenery's alone, and 2D keeps to the game's scissor |
| 23-4 | The scorecard's dimming covers only the 4:3 part, so the margins look brighter | fixed; a textured draw of an image that the GPU drew now samples its render target, margins and all, at the renderer's resolution, rather than its memory's 320 by 240 pixels |
| 23-6 | The HUD stays at its 4:3 places on a wide screen                           | fixed; the game tags the round's HUD by the side it keeps to, and the port moves each part out to that side's edge |
| 23-7 | In free camera mode, the character faces slide off the right side           | not a port defect: the game moves them out of the letterbox's way, past the screen's right side, as on the N64 |
| 23-5 | The background had "infinity trees on a conveyor belt" in the margins, and the distant hills stopped at the 4:3 edge | fixed; the distant scenery's strips now repeat on into the margins |

## Session 24: widescreen holes

Recorded in `24-widescreen-holes.txt`, at 16:9.

| ID   | Note                                                                       | Status |
|------|----------------------------------------------------------------------------|--------|
| 24-1 | The title screen's sides are white the first time it shows                 | fixed; the title covers only the N64's screen, so the flash before it stayed in the margins; it now clears them first |
| 24-2 | The overhead map shows only in 4:3, and the edges glitch                    | fixed; its repeating pattern now repeats on into the margins |
| 24-3 | The ground's textures go blurry or sharp as the camera moves                | not a port defect: the game draws only nearby ground with its fine textures, at 4:3 the same; a high resolution shows it more |
| 24-4 | The wipe to the next hole, and a flash after a shot, cover only the 4:3 part | fixed for the fades, the negative, slide-apart and the turn-away: the port captures the last frame on the GPU, margins and all, and draws them from it, wider; still open for the tiles, slices and spiral, which draw the CPU's copy |
| 24-5 | The sun is cut off at the 4:3 edges                                         | fixed; the game culled it past the 4:3 screen and drew it at the screen's coordinates; on a wide screen it culls it past the margins and tags it to move back into them |
| 24-6 | The wide screen wipes stop just short of the screen's edges               | open, parked |
| 24-7 | The transition with Toad's outline, going to a new hole, is still 4:3       | open, parked |

## Session 25: water

Recorded in `25-water.txt`, at 16:9.

| ID   | Note                                                                       | Status |
|------|----------------------------------------------------------------------------|--------|
| 25-1 | Aiming over water, the water draws over the bank in front of it; the free camera and the shot are right | fixed; the aiming view clears the depth, copies the saved frame's depth back in, then draws the water live, and the port's pass cleared the depth after the copy; a clear that waits now writes before a later copy; and the frames drawn between the game's skipped the copy, which goes into the depth image's memory, so they now take in its depth |

## Found by replays and comparisons

Not noted while playing, but seen in the port's own runs.

| ID  | Note                                                                       | Status |
|-----|----------------------------------------------------------------------------|--------|
| R-1 | A black wedge in the sky, top right, only in windowed runs; the RSP's sky triangles match a headless run's | fixed in 5ff456f5; it showed only on lavapipe, headless or not |
| R-2 | Frames differ from ares by up to a few thousand pixels: slightly darker overall, dither, two-texture blends, the tree line, the HUD and shadows | open |
| R-3 | AddressSanitizer stopped session 02's replay on choosing the mode: a preset's empty bet slot read before the stakes table | fixed in 829d5dc4 |
| R-4 | On the RTX 4070 each new blend state's pipeline takes about 59 ms to create, on first use, so the first screens hitch four times | fixed in 8a28d0ee; the backend now makes, before the first frame, the 13 pipelines that the recorded sessions use, so with a cold driver cache they compile at start-up, in about 410 ms, and none during play |
| R-5 | At 6x, the intro's distant skyline, a copied strip, was filtered: lighter where it met the sky, and its edges' alpha short of one | fixed in 58a97a2e; at 320x240 it moved the tree line closer to ares's, so R-2's tree line remains |
| R-6 | Session 12, Koopa Park's hole 8: the ground between the tee and the green looks dark | not a port defect: ares draws the same dark slope at frames 14600 and 14640, though by then its round has drifted from the port's (134 yards to go against 144) |
