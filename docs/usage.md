# Using ccxview

Open a file from the command line, with Open... (Ctrl+O), by dropping it on the
window, or by typing a path in the box. A `.stl` opened while a model is open
(dropped, picked with Open... or with Import STL... in Groups > Imported geometry
or the Model tab) is added to that model as imported geometry; with no model open
it is the model itself: its triangles become Tri3 elements, its vertices nodes,
both numbered from 1, so that the view, labels, measurements, selection, clip,
mirror and pictures work on it as on any mesh (no results; lengths as in the
file). To look at an STL alone while a model is open, start another ccxview with
it (`ccxview part.stl`, or drop it on a window with nothing open). Several files
dropped at once: the model first (a `.frd` before a `.inp`, `.fbd`, `.dat`), then
the `.stl` files as its imported geometry. A `.cel` (contact elements) or a `.nam`
(a warning node set) joins the open model the same way; with none open, the
model beside it opens and brings it.

The file dialog is the system's (the desktop portal on Linux): Open lists CalculiX
files and STL, Import STL lists STL files only. When there is none (bare X11, SSH)
ccxview's own browser opens instead, listing the same files; and when the system's
dialog does not come up (out of sight, or the portal does not answer), a second
click on Open or Import STL... closes it and opens ccxview's own.

## Command line

```sh
ccxview model.frd
ccxview model.frd --shot out.png            # render, save, quit
ccxview model.frd --export mp4              # animation video
ccxview model.frd --search shadow --shot s.png   # the search box pre-filled ("": the recent list)
ccxview model.frd --palette shad --shot p.png    # the command palette open, the query typed (no word: empty)
ccxview model.frd --field-picker S1 --shot f.png # the top bar's field picker open, the query typed (no word: empty)
ccxview model.frd --toolbar "tb:deform,tb:fit,|,tb:cmap,look_shadow"   # the top bar for this run: ids, "-" a gap, "|" a row break
ccxview model.frd --tab results --settings   # the left panel on a tab (model, results, view, render, export); the Settings window open
ccxview model.frd --toolbar-window          # open the Customize toolbar window (right-click the bar for it)
ccxview --check-cmds                        # check the feature table behind the search, then quit
ccxview model.frd --report model_report.md  # model summary (mesh, materials, sections, loads, constraints, steps) as Markdown, then quit
ccxview model.frd --report model_report.pdf # the same as a PDF (A4)
ccxview model.frd --export gif              # the same as an animated GIF (also gifsteps): bigger than MP4 for most
ccxview model.frd --export pvd              # every increment as .vtu + <model>_paraview.pvd, for ParaView (written at once, no progress box)
                                            #   models, useful for slides and chats; 256 fixed colours
ccxview model.frd --field DISP --vectors    # displacement arrows
ccxview model.frd --gp                      # Gauss points
ccxview model.frd --field STRESS --tensor ellipsoid   # stress glyphs: ellipsoid, superquadric, cross,
                                                      #   schultz-kindlmann, reynolds, hwy
ccxview model.frd --field STRESS --trajectories both  # principal stress trajectories: s1, s3, both
ccxview model.frd --field DISP --history 17 # node 17 over all steps
ccxview model.frd --field STRESS:SXX        # a field and its component, as the Fields tree names it
ccxview model.frd --csys sph,0,0,0 --field FLUX:Fr  # results in a spherical system about 0,0,0 (also global,
                                            #   cylx, cyly, cylz: cylindrical, the point on the axis)
ccxview plate.frd --field SHELL:Mxx         # shell section forces (with the deck): Nxx Nyy Nxy Mxx Myy Mxy Qx Qy
ccxview slab.frd --field REBAR:As_x_bot --opt rebar_fcd=20 --opt rebar_fyd=435 --opt rebar_cover=40 --rebar-window
                                            # concrete shell reinforcement per width: As_x_top As_x_bot As_y_top
                                            #   As_y_bot As_max As_total Conc_ratio Crushing (model units)
ccxview model.frd --gauss --avg-pct 75      # the .dat field as nodal values from the integration points, averaged below 75 %
                                            #   of the range (0: not averaged, 100: averaged); needs *EL PRINT, S (or another
                                            #   field) at the points in the deck; elements it did not print stay grey
ccxview femaster.frd --shell-side top       # element-nodal stress (IRTYPE 3, FEMaster): the shell surface shown: both (STRPOS on the
                                            #   positive-normal face, STRNEG on the reverse), top, bottom
ccxview femaster.frd --elem-avg scalar      # ... and whether the elements' values are averaged at the nodes: none (each element
                                            #   keeps its own, the default), scalar, tensor (components first); needs the .inp.
                                            #   Settings en_on, en_avg, en_side; the top bar's tb:sides picks the side
ccxview model.frd --calc "S1 - S3"          # a calculated field (Tresca)
ccxview model.frd --formula-lib my.txt      # the saved formulas (Calculated > Saved formulas): "name = expression" per line,
                                            #   # comments; default ccxview_formulas.txt beside the ini; Import... merges a file
ccxview model.frd --fail auto               # failure, per material; built-in presets where none assigned
ccxview model.frd --fail larc05:rf          # a failure criterion (strength materials in ccxview.ini)
ccxview model.frd --mesh quality            # mesh quality: scores quality hmqi ansys abaqus; measures size
                                            #   edgemin edgemax aspect sjac jratio skew anglemin anglemax warp shape
ccxview model.frd --linearize 38,54         # ASME stress linearization, node 38 to 54
ccxview model.frd --measure dist:16,71 --measure circle:16,419,1171 --measure-window
                                            # measurements by node id, repeatable: dist:A,B  angle:A,B,C (at B);
                                            #   --measure-window: the Inspector on its Measure tab
                                            #   circle:A,B,C; --opt meas_show=0|1|2: their labels give
                                            #   undeformed -> deformed, the undeformed, the deformed value
ccxview model.frd --field STRESS --integrate volume:EALL   # Integrals window: KIND volume (element set), surface
                                            #   (surface or a set's outer faces), nodes (a sum); TARGET a set or
                                            #   surface name, selection or shown; nodes:NSET@x,y,z: moment about x,y,z
ccxview model.frd --field FORC --integrate nodes:NLEFT --integrate-csv rf.csv   # headless: every step's row
                                            #   to the CSV, no window (field: --field, else STRESS / FORC for nodes);
                                            #   in the units the window would show: ccxview.ini, --opt units=1
                                            #   --opt unit_length=0 (an index: m) ..., then the model's .ccxview
ccxview run2.frd --compare run1.frd         # difference of two runs
ccxview model.frd --stl pin.stl --stl alt.stl --stl-alpha 0.4   # geometry that was not analysed, shown with
                                            #   the results (repeatable), see-through
ccxview pin.stl --labels node --measure dist:1,450   # an STL alone is the model (so is --stl with no model)
ccxview model.frd --browse-stl              # ccxview's own file browser, open to import an STL (--browse: to open a model)
ccxview contact.frd --contact-window --set STEEL_ON_STEEL --set-alpha ROCKER:0.3
                                            # Fields > Contact open with its settings window; a contact pair (or
                                            #   tie) ticked by name; an element set see-through (repeatable);
                                            #   contact.cel beside it is read
ccxview model.frd --cel run1.cel --opt cel_pick=4   # contact elements from another file (or a .nam); the list's
                                            #   iteration 4 (-1: the increment on screen); contact_show cel_master
                                            #   cel_front cel_surfs (the pairs' surfaces)=0|1
ccxview contact.frd --opt contact_draw=links --opt contact_by=status --opt deform_scale=30 --opt cel_true=1
                                            # the contact display, drawn one way: layer (an adhesive as thick as
                                            #   the gap, the default), links (open slave node to its projection),
                                            #   ccx (the .cel's elements); coloured by gap|cpress|cslip|cshear|
                                            #   status; the shape x30 with the gap drawn at true scale;
                                            #   cel_closed cel_open=0|1 (the balls); cel_gap_max cel_pen_max
                                            #   cel_tol cel_near: lengths, 0 automatic; cel_lo cel_hi: CPRESS ...
                                            #   colours' ends; cel_alpha cel_ccx_alpha (opacity), cel_min (the
                                            #   layer's least thickness), cel_edges=0|1; the old contact_mode=
                                            #   links,status,gap,solids,layer still works
ccxview model.frd --field STRESS --opt fields_open=STRESS   # a subgroup of Fields (and its options) opened
ccxview contact.frd --field CONTACT:STATUS --labels value   # the contact status as a field, named on the nodes
ccxview model.frd --opt deform_scale=1 --opt deform=0        # a fixed deformation scale; undeformed
ccxview tie.frd --set GLUE --opt tie_nodes=2 --opt model_alpha=0.4  # a tie's slave nodes: 0 tied and not tied,
                                            #   1 tied only, 2 not tied only, 3 none; the whole model see-through
ccxview model.frd --step 3 --look +z        # a step, a view direction
ccxview model.frd --opt t0_frame=1 --at-t0  # a static run at t = 0, the unloaded state (--opt t0_frame=1 alone: the
                                            #   step bar and Play start there)
ccxview model.frd --at-pos 2.5 --shot v.png # the step bar position 2.5 (1-based): half way from increment 2 to 3 (smooth steps)
ccxview model.frd --opt smooth_steps=0      # whole increments only; also interp_n (1..60 sub-steps), interp_sec (play, s per
                                            #   increment), interp_snap, interp_ticks, interp_modes
ccxview model.frd --no-panels --shot v.png  # the view alone, as H does
ccxview model.frd --glass 0.6               # glass panels (on by default): the view behind them too, at this opacity
                                            #   (0.2..1, default 0.7); not saved. --opt ui_glass=0: solid panels as before;
                                            #   ui_glass_boxes / _buttons / _headers= the widgets' opacity, ui_float=0 docked panes
ccxview model.frd --inspector 0             # the Inspector pane hidden (1 shown); --opt scene_on=0, scene_w=, insp_w=
ccxview model.frd --pick-kind node,face --probe-at 0.4,0.3   # what a click picks and a pick selects:
                                            #   node, element, face, edge, comma separated;
                                            #   a click at that point of the view (fractions)
ccxview model.frd --probe-tag 0             # no tag in the view beside what is probed (1 shown, the default)
ccxview model.frd --tag-groups node,selection   # the Inspect groups whose lines the tag shows: face, edge,
                                            #   components, node, element, checks (failure, mesh), nodes (the
                                            #   element's), selection, ip (.dat points); none; or the bits as a number (default checks,selection)
ccxview model.frd --faces set               # faces by: field, type, material, group, plain, set (the smallest
                                            #   element set holding each), section (the deck's *... SECTION)
ccxview model.frd --look studio           # the faces' light: flat (exact colours), headlight (render view off), studio (physically based, render view on)
ccxview model.frd --render-view off       # the plain view: flat / headlight light, the background colour, no floor, shadows, AO (on by default; key V)
ccxview model.frd --background abaqus    # the backdrop: plain, abaqus, ansys, studio (default), white
ccxview model.frd --render 64 out.png     # a rendered picture: 64 accumulated samples of the render view (smooth edges, calm AO), as a PNG
ccxview model.frd --clip-node 233 --opt clip_axis=0   # the clip plane through node 233 (file id), along the axis chosen
ccxview model.frd --clip-3 17,233,421 --opt clip_edges=1   # through three nodes (any angle; the circle's centre marked), element edges on the cut
ccxview model.frd --fly-clip 0.01           # free flight, the model cut 1% of its size ahead of the eye
ccxview model.frd --fly-hide 0.01           # ... or whole elements there hidden
ccxview model.frd --box 0.5,0.2,0.9,0.8     # box selection (fractions of the view; x0 > x1: crossing)
ccxview model.frd --select set:EHOLE --select add:ids:1-20 --selection-window
                                            # selection steps, in order (see Selection below), the
                                            #   Inspector on its Selection tab;
                                            #   --opt sel_filters=1: the tab's filter rows open;
                                            #   sel_open_pick / _names / _use / _named=0|1: its other parts
ccxview model.frd --find 120 --details      # probe node 120, the Inspector shown on its Inspect tab
ccxview model.frd --opt gizmo_style=cube    # the corner gizmo: axes (default), cube, both (axes + cube), balls, off; with --opt gizmo_size=1.5 gizmo_opacity=0.8 gizmo_cube_axes=0
ccxview model.frd --opt gizmo_style=balls --opt gizmo_menu=1   # Blender-like balls; the gizmo's right-click menu open (views, Set current view as home, Reset position)
ccxview --about                             # who made it, its licence, the libraries it uses
ccxview model.frd --menu 0.5,0.5            # the context menu at that point of the view (fractions)
ccxview model.frd --range 50,150 --opt oor_above=3  # the legend locked to 50 .. 150; values above it hidden (oor_above / oor_below: 0 the map's end colour, 1 grey, 2 a colour, 3 hidden)
ccxview model.frd --hide-set EHOLE         # hide a deck element set, the rest stays (repeatable; --set NAME marks one "only")
ccxview model.frd --title-block --opt "title_text1=Bracket rev B"  # the title block, a project line (title_label1..3 / title_text1..3)
ccxview model.frd --title-block --opt title_user=0 --opt title_file_date=1   # lines off by key: title_heading file solver analysis step scale units user date
ccxview model.frd --title-block --opt "title_text=Project: Bracket\nResult file: {file}\nDate: {date}"
                                            # the block's text by hand (\n between lines; placeholders as in features.md)
ccxview model.frd --title-block --opt "title_text=Step: {step_no:00}\nTime: {time:##0.000}\nScale: {scale:%.2f}" --export seqsteps
                                            # numbers at a fixed width (000.000 zero-padded, ###.000 space-padded, %8.3f)
ccxview model.frd --title-block --opt "title_date_fmt=%-d %b %Y"   # how {date} / {date_file} are written (strftime; %-d: no leading zero)
ccxview model.frd --title-window            # the title block and its settings window open
ccxview model.frd --labels node,value,loads # labels on the model, any mix of: node elem value evalue sets links loads supports materials gpvalue gpid minmax
ccxview model.frd --labels node,minmax --label-offset max:1:80,-60 --label-offset node:940:-40,30
                                            # a label moved by hand: KIND:ID:DX,DY px (x right, y down), repeatable;
                                            #   kinds node elem gp min max measure set link load support material
ccxview model.inp --opt sym_field=0        # masses, springs and couplings in their fixed colours (default: coloured by the shown field)
ccxview model.inp --opt sym_thin=1          # crowded supports and loads thinned to a pattern
ccxview model.frd --mesh-window --opt mq_lim_aspect=5 --opt mesh_warn_pct=2   # mesh report, own limits
ccxview model.frd --deck-window --step 2    # the Deck window: steps, model changes, submodel, amplitudes
ccxview model.frd --opt show_removed=1      # elements removed by *MODEL CHANGE drawn all the same
ccxview model.frd --max-fps 60               # at most 60 frames a second (Settings > Display; default 0: the display's rate)
ccxview model.frd --no-idle-skip             # draw every frame (default: only when something changes; ini idle_redraw = 0)
ccxview model.frd --no-sidecar              # neither read nor write model.ccxview this run
ccxview model.frd --opt key=value           # any setting of ccxview.ini for this run
ccxview model.frd --software                # CPU rendering
ccxview --check model.frd                   # headless parse for CI
ccxview --version                           # also -v
ccxview --help                              # the options and a few examples (also -h), then quit;
                                            #   an unknown option is an error (exit 2), not a file to open
```

`--opt` takes every key of `ccxview.ini`, for example `--opt bands=0`, and a few
of the model's view: `deform=0|1`, `deform_scale=S` (a fixed scale, shown),
`contact_draw=...`, `contact_by=...`, `contact_show=...`, `fields_open=...`, `clip_*`, `elem_mode`, `rep*` (applied again once the model
has loaded, over its `.ccxview`); more examples:
`--opt clip_on=1 --opt clip_axis=0 --opt clip_pos=0.4`, `--opt ui_theme="Catppuccin Latte"`,
`--opt sym_auto=0 --opt sym_size=5`, `--opt mid_faces=0`.

## The model's .ccxview

`model.ccxview` beside the model holds what was set up for it (see
[features.md](features.md)): an INI like `ccxview.ini`, written by ccxview when
something changes, in parts with a `# part` line before each. A key that does not
fit the model is skipped; a missing key leaves that setting as it is.

| Part | Keys |
|---|---|
| sets | `elsets_on`, `elsets_hidden`, `nsets_on`, `surfaces_on`: set names, `, ` between |
| see | `elset_alpha`: `ROCKER 0.3, ...` the element sets see-through; `pairs_on`: the ties and contact pairs drawn, by name |
| groups | `off_type`, `off_material`, `off_group`: the values switched off, as ranges (`1-4, 9`) |
| hidden | `hidden_elems`: element ids hidden by hand, as ranges |
| plain | symbols (`show_bc`, `show_loads`, `bc_scale` ...), legend look (`legend_fmt` ...), labels (`label_kinds`, `label_px` ...), `lin_asme`, `lin_q`, `model_alpha`, the contact elements (`cel_show`, `cel_master`, `cel_surfs`, `cel_front`, `cel_pick`), the contact display (`cel_draw`, `cel_by`, `cel_closed`, `cel_open`, `cel_true`, `cel_gap_max`, `cel_pen_max`, `cel_tol`, `cel_near`, `cel_lo`, `cel_hi`, `cel_alpha`, `cel_ccx_alpha`, `cel_min`, `cel_edges`), `tie_nodes` |
| units | `units` (the system), `unit_in_<quantity>` and `unit_<quantity>`: unit names (`MPa`), empty for the system's / as input |
| view | the keys of a view state file: `cam_*`, `step`, `field`, `comp`, `calc`, `gauss_field`, `fail_field`, `mesh_field`, `elem_mode`, `csys*`, `deform*`, `range_lock`, `rmin`, `rmax`, `clip_*`, `crop_*`, `mirror*`, `rep*`, `cyc_*`, the layers, `faces_mode`, `cmap`, `bands` |
| compare | `compare` (the other run's path), `compare_diff` |
| paths | `path` (`38, 54`: two node ids, or `38, normal` / `x` / `y` / `z`), `path_surface`, `path_open`, `path_lin`, `history`, `history_elem` |
| scl | `scl1`, `scl2` ...: `name; ax,ay,az; bx,by,bz; node; node or normal / x / y / z` (the nodes rebuild the line, the points are for reading) |
| stl | `stl1`, `stl2` ...: `shown (1 / 0); opacity; r,g,b; scale; path`, the path relative to the model's folder when the file lies in it or below it, else absolute; a file not found is left out with a message |
| measure | `measure1`, `measure2` ...: `distance 12 40`, `angle 1 2 3`, `circle 1 2 3` (file node ids) |
| labels | `label1`, `label2` ...: labels moved by hand, `node 940 12 -30`: the key's kind and id (a name may hold spaces), the offset in px from where the label would be |
| selections | `selection1`, `selection2` ...: a kept selection's name; `selection1_elems`, `selection1_nodes`: its element and node ids as ranges |

A long value continues in `key_2`, `key_3` ... .

## Selection

`--select SPEC` is repeatable and runs in order once the model has loaded (after
`--box`, before `--integrate`, so `--integrate volume:selection` works on it). A
SPEC may start with a mode, `new:` (the default), `add:`, `remove:` or `and:`
(intersect), then:

| SPEC | What it selects |
|---|---|
| `ids:1-100,205` / `nids:1-100` | element ids / node ids |
| `set:NAME`, `surf:NAME`, `NAME` | a deck set or surface (a bare name: a set, else a surface) |
| `type:C3D20R`, `mat:STEEL`, `mat:2` | every element of a type, of a material (by name or number) |
| `invert` | what is shown and not selected |
| `nodes`, `elements`, `elements-any` | the selected elements' nodes; the elements with every (any) node selected |
| `grow`, `shrink`, `boundary` | one layer more / less; the boundary's nodes and the elements on it |
| `lasso:x,y,x,y,...` | a lasso through those points (fractions of the view), the elements wholly inside |
| `part:EID` | every element connected to element EID |
| `face:EID:S3`, `face:EID` | the outer faces from that face of the element (any of its outer faces) up to the feature edges |
| `chain:NID` | the nodes along the feature edges through node NID, up to the corners |
| `takes:node,element,face,edge` (any of them; `both`: node,element), `facing:on\|off` | what the next steps take (the pick kinds) |
| `filter:x>10`, `filter:10<y<20`, `filter:r<5`, `filter:theta>30`, `filter:axial<2` | keep what lies there (of the selection, or of everything shown when nothing is) |
| `axis:z@x,y,z` | the axis r, theta and axial are about (through 0,0,0 when no point is given) |
| `field>100`, `field<5`, `top:5` | keep what the field shown puts above, below 100 / 5, in its top 5 % |
| `filter:type:C3D20R`, `filter:mat:STEEL`, `facing` | keep one element type, one material, the side facing the camera |
| `keep:NAME`, `named:NAME` | keep the selection under NAME (in model.ccxview); take a kept one (by the mode) |
| `hide`, `isolate`, `crop`, `clip`, `labels` | hide it, show only it, the crop box round it, the clip plane through its centre, labels on it only |
| `csv`, `inp:NAME` | `<model>_selection.csv`; `<model>_NAME.inp` with its `*ELSET` / `*NSET` lines named NAME |
| `clear` | nothing |

It prints what it selected and the field's max and min over it.

## Mouse and keys

3D mouse (SpaceMouse): it moves the model like a hand holding it (ini `ndof_on`, `ndof_speed`); button 1 fits the model, button 2 resets to the iso view. All three backends are untested on a device so far.
- Rotation turns about the point last grabbed by a mouse rotation (so the two agree); before any, or after Fit, a view preset, centre or a new model, about the view centre.
- Rotation uses the current screen axes, following SolidCraft's default object-mode
  convention: tilt forward/back pitches, twist spins about the screen's vertical,
  and tilt left/right rolls. The three components form one rotation, including at
  the poles and when the view is upside down. A rotational input outside the dead
  zone automatically enables View > Camera free rotation; pan/zoom alone do not.
  Mouse-only navigation can still use turntable, but the next 3D mouse rotation
  enables free rotation again. This corrects the previous default rotation direction;
  if you previously reversed tilt/spin/roll to compensate, clear those reversals
  before testing the new defaults. Translation, zoom and sensitivity are unchanged.
- Settings (the gear) > 3D mouse: on / off, speed, dead zone, which axis zooms (forward / back, or push down / pull up with forward / back then panning vertically), a reverse tick per axis (pan x, pan y, zoom, tilt, spin, roll), lock rotation, lock pan and zoom, dominant axis only (ini `ndof_*`). We read the device directly, so the zoom and direction settings of its own driver (3DxWare, spacenavd) have no effect on any platform: set them here. The group also says what is known of the device (macOS: driver not found / driver ready, no device reported / device reported / input received; the driver is looked for again every 5 s). Holding the cap or a button and switching windows lets go of it. To report a problem: start with `CCXVIEW_NDOF_DEBUG=1` in the environment (any platform): stderr then shows open, driver registration and device changes, and the raw axes of the cap as it moves (at most 20 lines a second).
- Linux: spacenavd running (its socket is looked for every 5 s, so it may start later; `SPNAV_SOCKET` overrides the path).
- Windows: works with or without 3DxWare (Raw Input), while the window has focus.
- macOS: 3Dconnexion's driver (3DxWare) installed.
- Web: not supported.

| Input | Action |
|---|---|
| left drag / right or middle drag / wheel | orbit / pan / zoom, about the point under the cursor; a left drag on empty space turns about where the cursor meets the box of everything drawn (copies too, clipping ignored), so it stays next to the model (Settings > Mouse: Rotate about the model's box) (View panel: up axis Y or Z, turntable (endless, over the poles too) or free rotation, cursor pivot on/off, rotation centre mark) |
| X / Y / Z held + drag | orbit about that world axis only |
| drag a label | move it (the camera stays); right-click it: Reset label |
| Ctrl+drag / Ctrl+right drag | box zoom / zoom by dragging up and down |
| Ctrl+click | as in CAD: each kind ticked in the pick row (node, element, face, edge) under the cursor into the selection, or out of it if it is in; the probe goes to it, the selection stays. A press and release that moved under 6 px is a click, not a box zoom. A plain click probes and clears the selection |
| Ctrl+Shift+drag | box selection, as in CAD, of the kinds ticked (nodes, elements, faces, edges): left to right takes what is wholly inside (blue), right to left what it touches (green), by the Selection tab's mode; selected elements are toned yellow and outlined, selected nodes are magenta dots, the probe goes to the field's max over them, the min beside it (balls on them: the Selection tab's mark max / min, off by default; also a button in Colours & legend). the Inspector's Inspect tab shows all about the node, element and selection |
| S | the Inspector's Selection tab (S again: back to Inspect): mode, box, click, lasso, faces, edge chain and part tools, invert, conversions, grow, shrink, boundary, by name, by id |
| Alt+drag, Alt+← → | roll about the line of sight |
| middle click, C | centre the view on the point under the cursor (new rotation centre); imported STL geometry counts as the model for this, for turning about the cursor, zooming to it, look at the face and box zoom |
| right click (no drag) | context menu: on the model probe, inspect (the Inspector on its Inspect tab), centre, look at the face, zoom to the element, history, path, through the wall, measure (distance, angle, circle from this node), clip here, copy, hide this element / material / type / set or show only it, integrate over its set; with a box selection hide or show only it, go to its max / min, copy its ids, save it as CSV, integrate over it; on imported STL geometry in front of the model hide it (and centre, look at the face); always fit, look from, show all, and on empty space reset, view back / forward, orthographic, free flight, save a picture |
| N | look normal to the face under the cursor |
| Ctrl+← → ↑ ↓ | turn the view 15° (with Shift 90°) |
| Ctrl+Z / Ctrl+Y | view back / forward |
| click / double-click | probe (the Inspector's Inspect tab, the status bar) / zoom to element |
| F, R, 1..6 | fit, reset, look from ±X ±Y ±Z |
| space, ← → | play, step |
| G | free flight (WASD, Esc to leave); View > Camera: the "eye" list cuts what lies just ahead, or hides whole elements there, to fly through walls |
| H | view only, for screenshots |
| V | render view on / off (studio light, backdrop, floor, shadows, ambient occlusion) |
| T | the probe's tag in the view on / off |
| [ / ] | hide or show the Scene pane (left) / the Inspector (right); the chevron buttons at their top corners do the same, and their inner edge drags them wider or narrower (both kept in the settings) |
| click the legend's unit / right-click the legend | units / legend settings |
| right-click the title block | its lines, date format, free text and the text they make, editable by hand (drag it to move it, like the legend) |
| tips (status bar) | tooltips on or off (kept in the settings) |
| Ctrl+O / Ctrl+E / Ctrl+F | open / save the picture of the view (with the Export picture's settings) / find |
| Ctrl+K (or Ctrl+Shift+P) | the command palette in the middle of the window: type what you want ("shadow", "background", "png"); Up / Down (they wrap), PageUp / PageDown or the mouse select; Enter runs it (a switch flips, an action runs, a list or number goes to its place; the selected one also shows its control in the row) and closes; Ctrl+Enter does the same and keeps it open; Alt+Enter or its "pin" puts it on the top bar; Esc or a click beside it closes. Empty, it lists the recently used, then a few suggestions. With "Command palette" off (Settings > Interface, `ui_palette=0`): the search box at the top of the left panel instead, Enter goes to the first result |
| Ctrl+1 .. Ctrl+5 | the left panel on Model, Results, View, Render, Export (it shows if hidden) |
| Esc | cancel a pending pick (path end, measurement nodes), close the menu, put a selection tool down, clear the selection |

## Where things are

The left panel has five tabs, **Model | Results | View | Render | Export**, and a gear for the
Settings window (interface, display, background, mouse, 3D mouse, keys and mouse). `--tab`
picks the tab at start. Ctrl+K searches everything, whichever tab it is in.

With the **icon rail** (on by default; Settings > Interface "Icon rail", `ui_rail=0` for the
text strip) the tabs are icons in a thin strip at the window's left edge: cube Model, bars
Results, eye View, sun Render, arrow-out-of-a-tray Export; at its foot a magnifier (the
command palette) and a gear (Settings). A click on the open tab's icon hides the panel and
the view takes its room (kept: `scene_on`); any icon opens it on its tab. Ctrl+1..5 pick a tab.

The top bar's **field picker** (on by default; "Field picker", `ui_field_picker=0` for the two
lists) is one button, "STRESS › von Mises". Its list: a search box on top; empty, the step's
fields on the left and the browsed field's components on the right (Left / Right browse the
fields, Up / Down the components); typed ("S1", "mises"), the components that match. A click
or Enter shows one and closes the list, Esc closes it; the wheel over the button steps the
component. The bar ids `tb:field` and `tb:comp` both stand for it.

- **Model > Layers**: faces, edges, outline, nodes, Gauss points; the arrows,
  glyphs and trajectories of the field shown (their settings: its options in
  Fields), supports, loads, springs.
- **Model > Groups**: element types, materials, sets and surfaces of the deck (right
  click a set or surface: integrate over it); the eye before a type, material,
  group or element set shows or hides it, an element set's "only" shows only the
  sets marked so; an element is shown when every filter lets it through (hiding
  wins), and Show all at the top undoes every one but crop and clip; Imported geometry: STL files shown with
  the results, each with show / hide, colour, opacity and unit scale.
- **Faces colouring**: one of field, type, material, group, plain (Layers >
  Faces). Picking any field colours the faces by it; a group's swatch or the
  Faces list colours them by groups again.
- **Results > Fields**: a tree. Contact first (when there is contact: show, pairs, how
  it is drawn and coloured, nodes, increment, opacity; more... for its
  settings window), then the results of the step, each a subgroup with its
  components and invariants and, nested, its "options" (arrows of a vector;
  glyphs, principal directions, trajectories of a tensor; REBAR's fcd, fyd,
  cover; a .dat field's Gauss points); the shell section forces (SHELL, with
  the deck) and the reinforcement of concrete shells from them (REBAR), integrate... (the field's integrals over a set at every step),
  calculated fields, failure criteria (Strength materials... for the data),
  mesh quality (Mesh quality... for the summary and worst elements).
- **View**: look from, camera, colours and legend, symbol sizes, copies (mirror, replicate,
  cyclic symmetry), clip and crop; Measurements... and Selection... (the Inspector's tabs).
- **Render**: the studio look, Render image. **Export**: Export picture... (quality, look, background, overlays) and Save (Ctrl+E), animations, data, the file (compare, watch, reload).
- **Inspector** (right panel): tabs Inspect, Selection, Measure.
- **Toolbar**: deformation scale, animation, colour map, bands, orthographic (customizable: right-click).
- **Status bar**: units, messages.
