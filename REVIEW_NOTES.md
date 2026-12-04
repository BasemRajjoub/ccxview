# Review notes: open issues and the playback / animation report (Dec 2026)

Branch: `claude/vigilant-carson-qjlfqd`. Nothing is merged, released or posted to GitHub.
The suggested replies below are drafts for you to edit and post yourself.

## 1. The user's report (anirudhnehra, #55, points 2-3)

> Performance is choppy when playing and zooming/rotating at the same time. Play hangs between
> increments and is slow to respond to start/stop clicks. Ctrl+K during playback is slow. The
> animation doesn't work like Warp By Vector in ParaView: the nut expands radially instead of
> turning. A turning animation in ~1 s isn't possible even at 30 fps.

### What I found

| Symptom | Cause | Status |
|---|---|---|
| Laggy camera, Play/Stop slow to react, Ctrl+K slow while playing | `frame()` (`src/app.c`) called `app_set_step()` on the render thread whenever `1/fps` had passed. On a big model, one increment costs more than a frame: decoding DISP and the shown field, then the per-element work. So at a high fps **every** frame was a heavy one, and the camera, buttons and typing only got time between them. Measured on a synthetic 192k-node nut: ~20 ms per increment (binary file); ASCII decode alone is ~20 ms per field. Anirudh's 991k-element model with an `.inp` will be several times that. | **Fixed:** adaptive pacing. The next increment waits at least as long again as the last one took, so ≥ 50 % of the time stays free for the camera and the UI. |
| Every loop of Play re-decodes everything | The decoded-field cache had only **8 slots** (`CV_CACHE_N`), with a 768 MB byte budget. Playing 30 increments × (DISP + field) evicted everything each loop. | **Fixed:** 64 slots. The byte budget is unchanged, so memory use stays bounded; a played loop now stays decoded when it fits the budget. |
| "Nut expands radially instead of turning" (1) | **Animate** scales one increment's displacement from 0 to 1. That's a linear warp: for a rotation, the intermediate frames lie on the chord, so the nut shrinks/grows. ParaView's Warp By Vector with an animated scale factor does exactly the same. What he wants is **Play** (step through increments at scale 1). With Animate *and* Play both on, every increment also swung 0→1, which looks like pulsing/expansion. | **Changed:** while increments play (Play or a steps export), Animate is held at the true shape for static increments. Mode shapes and steady-state steps keep their swing. |
| "Even with scale factor 1 … expanded radially" (2) | **Real bug.** The auto scale is computed at load from the **last** step's DISP only. If the last increment moved less than earlier ones (a nut turned back near its start, an unload), the auto scale is huge and the earlier increments blow up. Reproduced with a ring turned 0.999 revolutions: auto scale ≈ 33, and increment 8 renders as a flat, radially exploded ring. | **Fixed:** when an increment shown under auto scale exceeds the 10 % target by 50 %, the auto scale is lowered to fit it (never below 1). It's one O(n) pass that only runs while auto > 1, with no extra decoding at load. |
| "Even with scale factor 1" (3): typed scale doesn't stick during playback | **Real bug.** Ctrl+K / palette "Deformation scale" wrote `G.deform_scale` but left `deform_auto` on, so the next increment (Play, arrow keys) silently put the auto scale back. The toolbar box had a smaller variant: Enter on the same number it already showed kept auto on. | **Fixed:** the command now switches auto off (as the toolbar does), and Enter in the toolbar box always does. |
| "Can't get a turn in ~1 s even at 30 fps" | Mostly the two items above: each increment cost more than 1/30 s, so the real rate was far lower. The fps box allows up to 60. | Improved by pacing and caching. Real speed is still bounded by decode + per-element work (see follow-ups). |

Screenshots of the auto-scale bug (before / after) are in the session scratchpad. They're not
committed: they come from a synthetic generator, which I can add as a test sample if you want.

### Changes on the branch

- `src/app.c`: play pacing (`gap ≥ 2 × cost of the last step change`). Animate is held at 1 for static increments while they play.
- `src/app.h`: `CV_CACHE_N` 8 → 64.
- `src/app_field.c`: auto scale comes down when an increment exceeds it.
- `src/app_cmds.c`: the `deform_scale` command switches auto off (`x_dscale`).
- `src/ui_tbar_items.c`: Enter in the scale box always switches auto off.
- `docs/features.md`: Animate vs Play explained.
- `make test`: 32152 checks, 0 failed (with #60 merged). `make uitest` under Xvfb: 153 cases, 0 failed (run before #60 was merged).

### Not done; recommended follow-ups (bigger)

1. **Decode the next increment in the background.** Prefetch DISP + the shown field for `step+1` on a worker thread into a private buffer, and hand it to the cache on the main thread. That hides the decode cost entirely. It needs care: `cache_get` and `G.msgs` aren't thread-safe, and `deck_localize` / `units_apply` must be checked for globals. This is the real fix for "as smooth as ParaView" on 1M-element models.
2. **Per-element work per increment.** `cv_elem_mean`, `refresh_tri_values` and the refresh chain in `refresh_field()` (vectors, tensors, trajectories, linearization, path, history, integrals, labels) all run on every increment. Most are no-ops when off, but it's worth profiling on Anirudh's real model with his `.inp`: contact display and highlights move with the shape.
3. **A "play the whole run in N seconds" option** (duration instead of fps) answers "turn in 1 s" directly, together with linear interpolation between increments for smooth slow motion. Interpolating DISP between two close increments is accurate enough for rotations, unlike the single-increment swing.
4. **Auto scale at load:** if you prefer a scale that never changes mid-play, sample a few evenly spaced steps at load when the last step's peak is tiny (< 1e-3 × size). That costs extra decodes only in that case.

### Suggested reply (draft, not posted)

> Thanks Anirudh, this was very useful. Three things were going on:
> 1. **Lag while playing:** each increment was decoded and prepared on the drawing thread, as often as the fps asked, so on a big model every frame was busy and the mouse, the Play button and Ctrl+K had to wait. Playback now leaves at least half the time to the view and the panels, and the increments stay decoded after the first loop.
> 2. **Radial expansion:** *Animate* swings one increment's displacement from 0 to its value (like Warp By Vector with an animated scale factor), and a rotation scaled linearly grows and shrinks. To see the nut turn, keep the scale at 1:1 and press **Play** (space): each increment then shows its true shape. Animate now pauses on static increments while Play runs.
> 3. **Scale 1 not sticking:** two real bugs. A scale set from Ctrl+K didn't switch "auto" off, so the next increment put the auto scale back. And the auto scale came from the last increment only, so a nut that ends close to where it started got a huge exaggeration. Both are fixed for the next version.
>
> Could you try it on your nut model when it's out and tell me how smooth it feels?

## 2. Open issues: quick triage

| # | Title | Effort | Recommendation |
|---|---|---|---|
| #43 | Freeze on "lock range" / slow with `.inp` | none | Fixed in 0.1.22 / 0.1.25. Reporter said "I'll try on a larger data set". Close after a short ping, or let #55 carry the rest. |
| #55 | 0.2.0 test thread | — | Points 2-3 handled above. The rest (orientation cube, flatter "Ansys-like" shading preset, VTU/PVD export of all steps, t = 0 frame, clip plane snapping to nodes, per-file settings) are feature requests. Note: per-file settings partly exist already (the `.ccxview` sidecar): point him to it. |
| #59 | CalculiX 2.24: accelerations in results | small, needs a sample | `units.c` already knows a field named `ACC`. Need a 2.24 `.frd` to confirm the block name, and that it is treated as a vector (arrows, magnitude, cylindrical). Ask the reporter for a small file. |
| #60 | Spherical coordinates | small | **Done on this branch** (see below): same machinery as cylindrical, new choice "spherical". Reply with the sphere test once released. |
| #61 | Automatic updater | medium, divisive | A second user (disla2) explicitly wants **no network access**. Suggest: no automatic check. At most an opt-in "Check for updates" button that only opens the Releases page in the browser, or just the link in About. Reply politely that offline-by-default is deliberate. |
| #52 | FEM model summary report | done | Shipped (Markdown/PDF report). Close if the reporter is happy. |
| #41 | 3D mouse | blocked on hardware | Backends are in (TODO.md). Needs a tester with a device: ask in the issue. |

### What's good
- The code is very consistent and heavily commented. The field cache, the lazy decoding and the idle/paced redraw make it easy to reason about cost.
- Good automated coverage: 32k unit checks, plus a scripted UI test that runs under Xvfb.
- Response quality in the issues is excellent (fast fixes, clear explanations).

### What's less good / risks
- Heavy work runs on the render thread in several places (step changes, contact view). A background-job pattern exists (`G.job`) and could be reused for prefetch.
- `deform_auto` has two writers (refresh on step change, and the UI). Any new control that sets the scale must remember to switch auto off. A single `app_set_deform_scale()` would remove that trap.
- The auto scale depends on which step happens to be last.
