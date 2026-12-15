# Features

What ccxview does, in full. The short version is in the [README](../README.md).

## Overview

![demo](demo.gif)

- **Results as you expect them.** Contours on faces, edges and nodes, deformed
  shape, animation, vectors, principal stresses, tensor glyphs, stress
  trajectories, Gauss points, probe with full node and element details,
  CAD-style box selection with its max and min, history and path plots.
  Labels on the model: ids, values, the n largest and smallest, set and
  material names, loads and supports, any mix, thinned to stay readable.
- **The deck on the model.** Supports, loads, thermal loads, bolts, springs and
  constraints of the step on screen, each with its own 3D symbol.
- **True to the element.** Quadratic elements are drawn and cut through their
  mid-side nodes; shells and beams as CalculiX expands them.
- **Engineering tools.** ASME VIII-2 stress linearization, shell section
  forces and moments per width (Nxx .. Mxy, Qx Qy) from the expanded shells'
  stresses and the reinforcement of concrete shells from them (sandwich model,
  Wood-Armer), calculated fields from a formula (`S1 - S3`, `MISES / 235`),
  composite and metal failure criteria (Hashin, Puck, LaRC05, Tsai-Wu, von
  Mises, ...) with built-in composite, metal and plastic presets, mesh quality
  (aspect ratio, Jacobians, skew, warpage, ...) with your own limits and a
  report, unit conversion, comparison of two runs, cylindrical systems.
- **Cut and copy.** Clip plane with a filled cut, crop box, mirror, cyclic
  symmetry, replicate. Fly through the model: the eye cuts its way in, or
  hides the elements in front of it.
- **Export.** PNG, MP4, CSV, VTK, all scriptable from the command line.

## Speed

- A 5 million element model (800 MB binary `.frd`) is read in under half a
  second and its surface built in under one; see [build.md](build.md#timing) for
  the numbers and how to measure your own.
- Fields are decoded only when shown, so a file with hundreds of steps opens as
  fast as one with a single step.
- Symbols, vector arrows and Gauss points are drawn by GPU instancing and
  impostors: one stored shape, a few numbers per item.
- The clip plane's filled cut is prepared once per direction; moving it costs
  about 10 ms on 5 million elements.
- Renders on OpenGL 4.1 when a driver exists; otherwise ccxview restarts itself
  on Mesa's software renderer. The browser build runs on WebGL2.

## Files

- `.frd` results (ASCII and binary), `.dat` integration-point output, `.sta` /
  `.cvg` convergence, `.inp` decks, cgx `.fbd` geometry.
- A `.inp` opens on its own: mesh, sets, surfaces, materials, supports and
  loads. With the `.frd` beside it, both are shown together.
- Results of other solvers that write `.frd` (FEMaster) are read too, including
  their tensor order and shell top / bottom fields.
- Damaged records are skipped and listed in the message window, never a crash.
- `.stl` geometry (binary and ASCII) imported beside the results: see below. An
  `.stl` opened with no model open is the model: a mesh of Tri3 elements (welded
  vertices the nodes, both numbered from 1), no results, so that turning, zooming,
  labels, measurements, selection, clip, mirror and pictures work on it as on any
  mesh; the status bar says "STL geometry".
- `jobname.cel`, the contact elements CalculiX made in each iteration, and
  `jobname_WarnNode*.nam`, the node sets of its warnings (the slave nodes a tie
  could not tie): read with the model when they lie beside it; see Contact and
  ties below.

## Elements

Hex, tet, wedge, shells, plane and axisymmetric elements, beams, trusses,
springs, dashpots, masses, gaps, rigid bodies, couplings, ties and contact
pairs. Quadratic elements are drawn through their mid-side nodes, so the colours
and the shape follow every node; the full list is in
[keywords.md](keywords.md#element-types).

## Fields

What colours the faces (#26): the field, the element type, the material, the
group, one plain colour, the element set or the section (#30), one at a time
(Layers > Faces). By set, each element takes the smallest deck set that holds
it, so the parts show rather than EALL; by section, the deck's *SOLID / *SHELL /
*BEAM SECTION ... that names it (`solid: EALL (STEEL)`); elements in none are
grey. Types, materials, groups, sets and sections share one palette of 12
clearly distinct colours, golden-angle hues beyond. Choosing a field
takes precedence: picking any field -- a component in the Fields tree or the
top bar, a calculated formula, a failure criterion, a mesh quality measure,
SHELL / REBAR, CONTACT, a `.dat` field, `--field` / `--calc` / `--fail` /
`--mesh` -- colours the faces by it at once, even when they were coloured by
material or group, and clicking the field already chosen does it too. The
other way round, picking a group's colour swatch (Groups) or an entry of the
Faces list colours them by that. While the faces show something else, Fields
says so ("faces: by material") with a "show field" button, and the legend
lists the groups' colours by the names Groups shows. A saved view or a reload
keeps the colouring it had; `--faces material` wins over `--field`
(`--faces field|type|material|group|plain|set|section`).

The Fields section is a tree: each field (DISP, STRESS, ... SHELL, REBAR,
Calculated, Failure, Mesh quality, a `.dat` field) is a subgroup listing its
components, and holds its own controls in a nested "options" subgroup where it
has any: a vector's arrows (on, coloured, size %), a tensor's glyphs (on,
style, size, coloured), principal directions and stress trajectories (on,
family, spacing), REBAR's design values, a `.dat` field's Gauss points (on,
x-ray, size). Changing an option of a field not shown shows that field first.
Layers keeps a tick for the arrows, glyphs and trajectories of the field shown,
mirrored, so they can still be switched off where they were; Gauss points stay
in Layers (they show a nodal field too). Big option sets that are set once stay
in windows opened from a button in their subgroup (Failure > Strength
materials..., Mesh quality..., Calculated > Formula..., Contact > more...).
`--opt fields_open=STRESS` opens a field's subgroup and its options and scrolls
to it. Contact is the first subgroup (see Contact and ties).

- Any result component as colour on faces, edges or nodes; per-element (flat)
  colouring; vectors and principal directions as 3D arrows.
- Stress and strain tensors as a glyph per element, six styles:
  ellipsoids (semi-axes |s1| |s2| |s3| along the principal directions);
  superquadrics (Kindlmann 2004: edged where two values are close, so rods,
  discs and balls tell apart from any side); the principal cross (a bar per
  value, heads out for tension, in for compression); Schultz-Kindlmann
  superquadrics (2010: any signs, mixed signs pinch the shape); Reynolds glyphs
  (the normal stress on every plane) and HWY glyphs (Hashash, Yao, Wotring: the
  shear stress on every plane). Coloured by the field, or by the sign (blue
  compression, red tension, with a key under the legend). Sized from the
  elements, moving with the deformed shape.
- Principal stress trajectories: evenly spaced curves along S1 and / or S3
  through the solid, the load paths, coloured by the principal value.
- Gauss points as balls at the integration points, coloured by the field, or by
  the exact values of a `.dat` file.
- A `.dat`'s integration point values in a table (#32): the Inspect tab's
  "integration points (.dat)" group for the probed element, a row per point,
  every component of the `.dat` field shown (else the first), von Mises for a
  stress, in the units shown; the point nearest the click marked. "show on
  model" colours the Gauss points by it; on the tag (`--tag-groups ip`), in
  "copy all". Loading a `.dat` says where its fields are.
- Nodal values from the integration points (#36, #37): a `.dat` field's "from
  integration points" (its options in Fields) draws the faces with values
  extrapolated to each element's nodes (hex, tet, wedge, shell-as-hex: the
  least-squares fit of the lower order field through the points, one point: the
  constant; mid-side nodes the mean of their corners, as CalculiX) and then
  averaged at a node by Abaqus' rule: the elements' values there differing by
  at most "average below %" of the range shown are replaced by their mean, else
  each keeps its own and the jump shows (0 = not averaged, 100 = all averaged,
  default 75; "keep materials apart" never averages across a material
  boundary). The scalar (Mises, a principal value, a component) is taken per
  element and node first, then averaged, so at 100 % von Mises differs a little
  from the `.frd`'s, which averages the components (the showcase: median 0.004 %,
  at most 6 % at the hole). The legend reads `(Avg: 75%)` or `(not averaged)`;
  probe, tag and Inspector give the value at that element's node. `--avg-pct N`,
  keys `nodal_recovery`, `avg_pct`, `avg_across_materials`. Needs the points
  printed (`*EL PRINT, ELSET=...` with `S`); elements without records stay grey.
  A million elements recompute in a fraction of a second on a field, step or
  component change and the slider then applies on release. FEMaster's element
  nodal blocks (IRTYPE=3) are read apart: results.md, Element-nodal blocks.
- Principal stresses, von Mises, magnitudes; cylindrical and spherical coordinate systems.
- Results CalculiX wrote in local systems (`*TRANSFORM`, `*ORIENTATION`, shells)
  are turned back to global with the deck beside them.
- Units: say what the file was written in, choose what to see, per quantity.
  Values are converted, not relabelled.
- Calculated fields: a formula over the results, shown like any field, with its
  history and exports: `S1 - S3` (Tresca), `MISES / 235`, `sqrt(D1^2 + D2^2)`,
  `if(MISES > 200, 1, 0)`. Components, magnitudes, von Mises and principal
  values by name, node coordinates `X Y Z`, the step `TIME`, and the usual maths
  functions.
- Shell section forces, the field `SHELL` beside `STRESS` when a deck with
  shells lies beside the `.frd`: CalculiX expands a shell into a solid (S3, S4,
  S6, S8 into C3D6, C3D8, C3D15, C3D20, a composite into one per layer), so the
  file holds stresses where a structural program shows forces. ccxview turns
  them back, per unit width: `Nxx Nyy Nxy` (membrane), `Mxx Myy Mxy` (bending),
  `Qx Qy` (transverse shear), in the shell's axes as CalculiX's: the element's
  `*ORIENTATION`, else the global x laid on the shell; a composite the
  orientation its layers share, else the global x. Each line of nodes through
  the thickness is integrated on its own, the stress taken linear between two
  nodes and quadratic through three (the corners of a quadratic shell), over
  the layers of a composite, then averaged at the nodes and shown on the whole
  expanded shell. `N = integral of s dz`, `M = integral of s z dz`, `Q =
  integral of the transverse shear dz`, z along the shell normal (e3) from the
  middle of the section, so `Mxx` is the moment of `sxx`, positive when the
  side the normal points to pulls (not the moment turning about x); `Mxy` is
  that of `sxy`. With `*SHELL SECTION, OFFSET=` the moments are taken about
  the reference surface as CalculiX defines it, the surface through the
  shell's nodes, `OFFSET x t` from the middle along e3 (0.5: the nodes on the
  +e3 face): `M = M(middle) - OFFSET t N`. Units are a force and a moment per
  width (N/mm, N mm/mm), in the units window like any quantity. History, CSV, labels and formulas
  (`SHELL_MXX`, `SHELL_NXX / 2`) work on it as on a field of the file.
  Caveats: Qx and Qy come from the solid's nodal transverse shears, which the
  expansion gives only roughly (the stress is extrapolated to the faces, where
  it should be zero); a composite's layers share the nodes between them, where
  CalculiX averages their stresses, so a jump in stiffness is smoothed. The
  sample `samples/shellplate` (an S8R cantilever plate, 100 x 20 x 2 mm) gives
  Nxx = 50 N/mm under a 1000 N pull and Mxx = 100.0 N mm/mm at the root under
  20 N at the tip (F L / b), integrated over the width.
- Reinforcement of concrete shells, the field `REBAR` beside `SHELL`: the
  steel area per width each face needs in the shell's x and y directions,
  `As_x_top As_x_bot As_y_top As_y_bot` (top: the +e3 face), their largest
  `As_max` and their sum `As_total`, the concrete's largest compression over
  fcd `Conc_ratio`, and `Crushing`, 1 where that is above 1. It is the
  three-layer sandwich model of Eurocode 2 Annex F and the fib Model Code at
  the ultimate limit state (a standard alternative to the facet method,
  Capra-Maury, of Code_Aster's CALC_FERRAILLAGE): two outer layers centred on
  the bars of each face, a cover c from it and z = h - 2c apart, carry
  `N / 2 +- M / z` (the moments about the middle of the section, whatever the
  OFFSET); in each layer the Wood-Armer / Nielsen rule with cracks at 45
  degrees, `Fx = nx + |nxy|`, `Fy = ny + |nxy|`, or, a direction compressed
  past the shear, no steel that way and `ny + nxy^2 / |nx|` the other; both
  ways in compression, no steel. `As = F / fyd`; the concrete's force over a
  layer 2c thick (h / 2 at most) against fcd. So pure bending gives `M / (z
  fyd)` on the tension face, a pull half to each face, a twist `|Mxy| / (z
  fyd)` both ways on both faces. The design values are the model's: concrete
  `fcd`, steel `fyd` and the cover `c` in REBAR's options in Fields
  (`--rebar-window` opens them), kept per model and as the default in
  `ccxview.ini` (`rebar_fcd`, `rebar_fyd`, `rebar_cover`; 20 MPa, 435 MPa,
  40 mm by default: C30/37 and B500 to Eurocode 2). The thickness h is the
  expanded shell's. With N and mm the areas are mm²/mm; the units window shows
  them as mm²/m (SI mm preset), cm²/m or in²/ft. Where 2c >= h there is no
  value. Transverse shear (the core) and compression steel are not designed.
  The sample `samples/slab` (a 4 x 4 m, 200 mm slab of S8R, simply supported,
  20 kPa) gives Mxx = -14.7 kN m/m at the middle (Kirchhoff 14.1) and so
  As_x_bot = 14 745 / (120 x 435) = 282 mm²/m there, and top steel at the
  corners from the twist.
- Failure criteria as a field, from the stresses in each element's material
  axes (composite layers, `*ORIENTATION`, cylindrical systems): maximum stress,
  Tsai-Hill, Tsai-Wu, Hashin, Puck (action plane), LaRC03 and LaRC05 for UD
  plies; von Mises, Tresca and Mohr-Coulomb for isotropic materials; Auto, the
  default, picks per material (LaRC05 for plies, von Mises for metals and
  plastics, Mohr-Coulomb for brittle ones), and any other criterion judges the
  materials of the other kind by theirs. Shown as
  exposure, reserve factor, failure index, governing mode, fracture plane angle,
  or fibre and matrix exposure apart; the probe names the mode. LaRC in-situ
  strengths follow the ply's thickness and place in the laminate.
- Mesh quality as a field, per element on the deformed shape of the step on
  screen at true scale, so a nonlinear run shows its elements distort step by
  step ("on the deformed shape", on by default; off, or a mode shape: the
  undeformed mesh): size (volume,
  area, length), shortest and longest edge, aspect ratio, scaled Jacobian,
  Jacobian ratio (through the mid-side nodes), equiangle skewness, smallest and
  largest face angle, warpage, shape factor. The Mesh quality window sums up the
  mesh (element types, nodes, materials, volume, extent) and gives each measure
  its range, mean, spread, the usual limit (Abaqus, ANSYS, Verdict), how many
  elements pass it and the worst element, one click away. Your own limits per
  measure, a verdict (good, warning up to a share you set, poor) and the whole
  table to the clipboard for a report.
- Overall mesh scores, each made the way its program makes it and explained in
  the window: ccxview quality (0 to 1, the weakest of the measures, each scored
  from its ideal to its limit), the HyperMesh quality index (penalties 0 at
  good, 1 at fail, 10 at worst), ANSYS Element Quality (C V / sqrt(sum e^2)^3)
  and the number of Abaqus Verify Mesh checks failed. The probe names the
  measure that sets the ccxview score.
- Shells, plane stress / strain, axisymmetric and beam elements, which CalculiX
  writes expanded into thin solids, are measured on the `.inp` element they were
  made from (its type and nodes, the layers of a composite on their shell, moved
  by the step's displacements) when the deck is beside the `.frd`: a shell's
  aspect ratio, skewness, warpage and scores, not those of a sliver of brick.
  The window says how many were measured so; without the deck, a mesh of mostly
  thin bricks is flagged as looking expanded ("open the .inp beside it"), in
  the window and the legend. A measure that applies to no element here says to
  which it does apply (shape factor: triangles and tets only). A score or ratio
  the same to four digits everywhere shows as one uniform value.
- Strength materials: Xt, Xc, Yt, Yc, S12, S23, Puck inclinations, fracture
  toughness, yield and ultimate strengths. Templates of well documented
  materials (the WWFE plies, IM7/8552, T800S/M21, AS4/PEEK, structural,
  stainless and quenched and tempered steels, aluminium and titanium alloys,
  grey cast iron, PEEK, PA66, PC, POM, ABS, PP), each with its source; elastic
  constants taken from the deck. Kept in the settings file, assigned per deck
  material. A deck material with none assigned takes the nearest template on
  its own, by its name (`S355`, `IM7/8552`, `PA66`, `steel`, `CFRP`...) or else
  its `*ELASTIC` data, with the deck's E, nu and `*PLASTIC` yield stress, so the
  field shows something from the start; the legend says which.

## The deck on the model

Supports, loads, thermal loads and constraints of the step on screen, each kind
with a symbol of its own: held and prescribed degrees of freedom, forces,
moments, pressures, edge loads, gravity, centrifugal load, bolt preload, heat
flux, film, radiation, given temperatures, springs, dashpots, masses, gaps,
couplings, equations and MPCs. Symbols are solid, sized from the model, and
follow the deformed shape; a bolt's preload sits on its section inside the
bolt, so it is drawn in front of the faces. [keywords.md](keywords.md) lists every keyword read
and what is drawn for it; `samples/symbols/` shows them all.

Masses, springs, dashpots, gaps and the spokes of rigid bodies, couplings and
DCOUP3D elements are coloured by the shown nodal field at their nodes (Layers >
Symbol sizes > "coloured by the field", `--opt sym_field=0` for the fixed
colours; on while the field is a nodal one, so not for element means, Gauss
points or element-nodal values). A spoke goes from its reference node's colour
to the colour of each driven node. A node the results do not hold (CalculiX
drops a coupling's reference node when only a constraint uses it) has no value:
its parts are grey, and its place and shift are estimated from the nodes it is
tied to. A mass or reference node can carry the extreme of a result, and it is
in no element, so the legend's automatic range takes in the mass, DCOUP3D and
reference nodes whose symbols are shown (the switches, the ticked links, the
crop box and hidden groups count), and the Min / Max markers can land on them.
A locked range stays as set. A DCOUP3D is drawn as a reference-node marker (three
bars) with the spokes of its `*DISTRIBUTING COUPLING`, not as a spring to the
ground. All of it rides on the same displacement as the model: the scale, the
animation, the second displacement of steady-state steps, smooth steps.

Loads with an `*AMPLITUDE` are drawn and labelled with their value at the time
of the increment on screen (tabular amplitudes, step or total time). Elements a
`*MODEL CHANGE` removed are hidden in the steps they are out, and left out of
the legend's range. In a submodel the DOFs and faces the global model drives
(`*BOUNDARY, SUBMODEL`, `*DSLOAD, SUBMODEL`) are drawn in blue and labelled.
Groups > "Steps, amplitudes ..." opens the Deck window: the steps with their
procedure and time, the one on screen, what each `*MODEL CHANGE` takes out or
puts back (and "show removed elements"), the submodel's global results and
driven sets, the amplitudes with their points. [results.md](results.md) lists
the result fields and what is done with each; `samples/modelchange/` shows a
model that changes from step to step and a submodel of it.

## Contact and ties

Fields > Contact, the first subgroup of Fields (shown when the deck has a
`*TIE` or `*CONTACT PAIR`, a `.cel` lies beside the model, or the `.frd` has a
`CONTACT` block), holds what is changed often:

```
v Contact                         [x] show
   Pairs      [x] A_GAP  [x] B_SLIDE ... [ ] E_TIE (tie)
   Draw       (o) layer  ( ) links  ( ) ccx elements
   Colour by  [gap v]   gap, pressure, slip, shear, status
   Nodes      [x] closed [x] open   [x] tied [x] not tied (ties)
   Increment  [on screen v]          (a .cel)
   Opacity    [-----o--]             (layer, ccx elements)
                                   [more...]
```

"show" (`--opt contact_show=0|1`, `cel_show`) turns all of it on or off: the
contact display, the ties' surfaces and nodes, the `.cel`'s master faces.
"more..." opens the Contact settings window with what is set once: true scale,
the colours' ends, tolerance and near distance, the layer's least thickness and
outline, "in front", the `.cel`'s master faces, the contact pairs' surfaces, the
key over the view, the model's and each element set's opacity, and what was
read (the `.cel`'s iterations, the warning files, closed / open / penetrating).
`--contact-window` opens the subgroup and that window. The colours are the
same everywhere, and a key in a corner of the view names those drawn (drag it
to move it; "key over the view" turns it off):

| Colour | What |
|---|---|
| blue | a master surface; the master face of a contact element |
| crimson | a slave surface, drawn half see-through over the master |
| purple | the slave lying on its master (crimson alone where it reaches past it) |
| green ball | a tie's slave node CalculiX tied |
| yellow ball | a tie's slave node CalculiX could not tie |
| orange outline | the slave face of a contact element (surface to surface) |

and the contact display's colours (below).

- See-through: Layers > opacity (`--opt model_alpha=0.4`) for the whole model,
  Contact settings for each element set (`--set-alpha ROCKER:0.3`, the two
  multiplied). See-through faces are blended over everything else, their far
  sides first and the near ones over them, as the imported geometry's: the parts
  inside, the contact zone, the deck's symbols show through, the model's own far
  side too. Coloured by the field or by group, in the PNG and the videos, kept in
  the model's `.ccxview`.
- Pairs: a tick per tie and contact pair (also Groups > Couplings, or `--set
  NAME` with the tie's or the pair's interaction name). A contact pair ticked
  (all are, at first) has its slave nodes in the contact display; its slave and
  master surfaces in their colours with "pair surfaces" (Contact settings,
  `cel_surfs`). A tie ticked draws its surfaces, on the model as it is deformed,
  with the very triangles of the faces they lie on, and its slave nodes:
  CalculiX writes those it cannot tie to `jobname_WarnNodeMissTiedContact.nam`
  (ccx 2.22; any `jobname_WarnNode*Miss*.nam` counts), read beside the model,
  its nodes drawn yellow and the others, the tied ones, green, both in front of
  the model (they lie between two parts). The tie's row says how many are not
  tied; Nodes > "tied" and "not tied" choose which show (`--opt tie_nodes=0..3`:
  both, tied only, not tied only, none).
- Contact elements: with `*NODE FILE, CONTACT ELEMENTS` in a step, ccx writes
  `jobname.cel`, the contact elements of every iteration (in `.inp` syntax, an
  element set per iteration named `contactelements_st1_in2_at1_it3`: step,
  increment, attempt, iteration). Read beside the model, opened or dropped while
  it is open (a `.cel` with no model open opens the model beside it), or
  `--cel FILE`. "Increment" lists the iterations; drawn are those of the
  increment on screen (the last iteration of its last attempt: what converged),
  following the time bar, or one iteration picked from the list (`--opt
  cel_pick=N`, the list's index from 0; -1 the increment on screen). Their
  master faces are drawn filled ("master faces", `cel_master`); surface to
  surface (a C3D8 of the master and the slave face, written once per
  integration point, so tens of times) the slave face outlined, each pair
  once. Their nodes are the model's, so they follow the deformed shape. "in
  front" (`cel_front`) draws the slave nodes and links in front of the model
  (they lie between two parts, under a part, and on an exaggerated shape a
  slave node sinks into its master face).
- The contact display: every slave node, those of the `.cel` set drawn (paired
  by CalculiX with a master face) and those of the slave surfaces of the deck's
  contact pairs ticked and active in the step (paired here with the nearest face
  of the pair's master surface, so the open nodes CalculiX writes no contact
  element for are there too), is projected onto its master face on the true
  deformed shape (coordinates plus DISP, whatever the scale on screen): the foot
  (clamped to the face), the face's normal there, the signed gap. The gap used
  is `COPEN` where the `.frd` has it (CalculiX's own, right also in the first
  increment of an initially overclosed contact, where it adjusts the
  overclosure and the geometry disagrees with it), else the measured one; the
  key says which. Closed: `CPRESS` > 0 (a slave node missing from a `CONTACT`
  block is open, as CalculiX writes only those in contact), else a gap within
  the tolerance, else a contact element. "Draw" is one choice (`--opt
  contact_draw=layer|links|ccx`, which also turns "show" on):
  - layer (the default): an interface layer, drawn like an adhesive filling
    the gap. Over each slave face of the deck's contact pairs a solid (a
    hexahedron on a quadrilateral face, a wedge on a triangle; the corners of a
    quadratic face), its bottom the slave face, its top each corner's foot on
    its master face: as thick as the gap at every corner, and no thickness
    where the contact is closed. Where a corner penetrates its master the top
    lies inside the slave body: the solid turns inside out, its faces with such
    a corner are outlined magenta (the penetrating colour); the key counts
    them. "Opacity" (`cel_alpha`, 1 solid; less: its far side shows through),
    "layer outlined" (`cel_edges`), "least thickness" (`cel_min`, model units,
    0 none: a closed face still shows a thin coloured skin, grown towards the
    master). It follows the shape drawn (its top moves with the master face,
    its bottom with the slave nodes). Only a picture of the contact, not an
    element of the model: nothing is picked, probed or labelled on it. It
    needs the deck's contact pairs (their slave faces).
  - links: a line from each open slave node to its foot on the face. A closed
    node sits on its face: no line, whatever the in-plane offset to the face's
    centre.
  - ccx elements: the elements as CalculiX wrote them (cgx draws them so): one
    slave node paired with one master face, hence pyramids (a tetrahedron on a
    triangle; a prism between the two faces surface to surface), see-through
    ("Opacity", `cel_ccx_alpha`), outlined.

  "Colour by" (`--opt contact_by=gap|cpress|cslip|cshear|status`) colours the
  chosen drawing and the balls: the gap (red into the face, yellow, green at 0
  and within the tolerance, cyan, blue wide open), `CPRESS` (0 where open:
  CalculiX writes it negative there), `|CSLIP|`, `|CSHEAR|` (both from their
  two components; Turbo, from "colours from" to "colours to" in Contact
  settings, 0 for 0 and the largest shown), or the status, as Ansys' contact
  tool and Abaqus' CSTATUS show it (the layer a patch per corner, the ccx
  elements by their slave node):

  | Colour | Status |
  |---|---|
  | grey-blue | far open: open wider than the near distance |
  | yellow | near open: open within the near distance |
  | orange | sliding: closed, `|CSHEAR|` at `mu CPRESS` (or frictionless) |
  | dark red | sticking: closed, `|CSHEAR|` below `mu CPRESS` (mu: the pair's `*FRICTION`) |
  | light orange | closed, stick or slip unknown (no `CSHEAR`) |
  | magenta | penetrating: closed and deeper into the face than the tolerance |

  "Colour by" and the `CONTACT` field agree: picking `CONTACT`'s `CPRESS` (or
  `COPEN`, a `CSLIP`, a `CSHEAR`, `STATUS`) in Fields colours the contact by
  it, and while the model shows `CONTACT`, "Colour by" picks the matching
  component for the model too (with another field shown, the model keeps it).
  The status is a field as well: `CONTACT`'s last option `STATUS` (`--field
  CONTACT:STATUS`), its numbers 0 far open, 1 near open, 2 sliding, 3 sticking
  (Ansys' numbering), 4 closed, 5 penetrating, named in the labels on the
  model, the probe and at the legend's ends (coloured by the colour map, not
  the fixed colours). "Nodes": the closed slave nodes as filled balls, the open
  ones as rings, in the colours of the value (`cel_closed`, `cel_open`).

  The old `--opt contact_mode=links,status,gap,solids,layer` (or its bits 1 2 4
  8 16) still works: links, ccx elements (solids) or the layer, and status or
  gap the layer coloured by them.

  The gap colours run from the "overclosure to" end (0: the deepest shown, at
  least the tolerance; `cel_pen_max`) to the "gap colours to" end (0: the widest
  shown; `cel_gap_max`); `CPRESS`, `CSLIP`, `CSHEAR` from `cel_lo` to `cel_hi`.
  The tolerance (`cel_tol`, 0: 0.5 % of the master faces' mean edge) and the
  near distance (`cel_near`, 0: 10 %) are lengths in the model's units. The key
  over the view shows closed / open / penetrating, the bar of the value with its
  ends, and with the shape exaggerated "gap on screen x30, colours true scale":
  the screen then shows the initial gap plus 30 times the motion, so a closed
  node seems to sink 29 times its overclosure into its face while its colour
  stays the true gap. "gap at true scale" (`cel_true`) draws each slave node at
  its foot plus the true gap along the face's normal instead, so the gap drawn
  is the real one on the exaggerated model, and makes the layer as thick as the
  true gap. All of it is kept in the model's `.ccxview`.
- The `CONTACT` results (`*CONTACT FILE` or `*NODE FILE` with `CDIS`, `CSTR`) are a
  field like any other: `COPEN`, `CSLIP1`, `CSLIP2`, `CPRESS`, `CSHEAR1`,
  `CSHEAR2`, on the slave nodes of the active contact elements only, so they
  colour the slave surface and leave the rest grey (no value). To see `CPRESS`
  on a slave face lying on its master: hide the master's element set (the eye in
  Groups) and look at the slave from the master's side, or make the master
  see-through.

`samples/contact/` holds a rocker pressed onto a plate, node to surface
(`contact.frd`, `.cel`, 3 increments, the contact strip widening) and surface to
surface (`contact_s2s`); `samples/contact_gap/` a block standing tilted on a
plate, its gap 0 .. 0.5 along x, pushed until a third of it closes: with c0 at
its default (contact elements for the closed nodes only), with c0 = 1 (for every
slave node), initially overclosed, and with friction and a sideways push
(`contact_gap_fric`: sticking and sliding nodes; `scripts/gen_contact_gap.py`,
checked by `scripts/contact_gap_check.py`); `samples/tie/` a block tied onto a base it overhangs,
with the warning file of the 24 slave nodes past the master's end
(`scripts/gen_contact.py`, `scripts/gen_tie.py`, solved by
`scripts/solve_showcase.sh contact contact_s2s` and `... tie`).

### Contact showcase

`samples/contact_showcase/contact_showcase.frd` holds five small, separate
models in one deck, each with its own parts, contact pair (or tie), supports
and loads, solved together in one static step of 8 fixed increments, so the
time bar (or play) shows each behaviour develop. Their sets are named after
them (`A_GAP_BLOCK`, `A_GAP_SLAVE`, `B_SLIDE_PLATE`, ...); A, B, C stand in one
row, D and E in front of them:

- A, gap closing (`A_GAP`): a block standing tilted on a plate, pushed down;
  the contact spreads from its low edge, 7 of its 77 slave nodes closed in the
  first increment, 51 in the last. Links, or coloured by status (open, near,
  closed); the layer by gap seen from below with `A_GAP_PLATE` hidden.
- B, sliding (`B_SLIDE`, friction 0.3): a block pressed (increments 1-2), then
  pushed along x: every node sticks until increment 4, increment 5 has 21
  sticking and 42 sliding (from the leading edge back), from 6 on all slide;
  `CSLIP1` grows to 0.026 mm. Status; `--field CONTACT:CSLIP1` from below.
- C, lift-off (`C_LIFT`): a block pressed through a rigid top (a `*RIGID
  BODY`), then the top turned about y: 35 of 77 nodes lift off, the gap at the
  edge 0.038 mm. Links and status from the side, the shape exaggerated.
- D, interface opening (`D_LAM`): a laminate, a thin top layer on a thicker one,
  held down by a pressure while its end is pulled up 0.6 mm; the interface is a
  frictionless contact that takes no tension, and it opens from the end, the
  front running 12 to 25 mm in. CalculiX 2.22 has no cohesive contact, so
  this is the opening of an interface without strength, not delamination.
  Links and gap from the side.
- E, tie (`E_TIE`): a block tied onto a base it overhangs, the meshes not
  matching; ccx writes the 18 slave nodes past the base's end to
  `contact_showcase_WarnNodeMissTiedContact.nam`. `--set E_TIE`.

A surface to surface pair is not among them: ccx 2.22 stops ("element slave
surface ... does not exist") when one deck mixes node to surface and surface to
surface pairs (`samples/contact/contact_s2s` is one). Overview and a close-up:

```sh
ccxview samples/contact_showcase/contact_showcase.frd --opt contact_by=status \
  --opt model_alpha=0.35 --opt deform_scale=10 --faces plain --step 5
ccxview samples/contact_showcase/contact_showcase.frd --field CONTACT:CSLIP1 \
  --hide-set B_SLIDE_PLATE --look -z --target 75,0,0 --zoom 5 --step 8   # B from below
```

The contact key counts the slave nodes of every pair, also of the models
hidden. `scripts/gen_contact_showcase.py` writes the deck,
`scripts/solve_showcase.sh contact_showcase` solves it (about 10 s).

## Selection

One tab of the Inspector pane, Selection (S, the top bar's Select, View >
Selection..., the context menu, or "more: the Selection tab" in the Inspect
tab), for everything that picks elements and nodes. While a selection exists
the Inspect tab shows it on top: its size, max and min with a "go to" each,
integrate, hide, isolate and ids on it. Under what is selected its parts fold by their headers
(pick and tools, by name and id, filters, use, kept by name); each stays as
it was left, and at first the filters and the kept ones are folded:

- Mode: what is picked next replaces the selection, is added to it, removed
  from it, or intersected with it. The mode applies to every way of selecting.
- Takes: the same kind boxes as the Inspect tab's pick row (one setting):
  nodes, elements, faces, edges, any of them. Faces: the outer faces with every
  node in the box (right to left: any); edges: the outer faces' edges (and
  beams') with both ends in it (either). Selected faces are toned and their
  edges dotted, selected edges dotted along the mesh's own edge (through the mid
  node when the faces are drawn so). Only the side facing the camera (nodes on
  faces turned toward it, elements and faces turned so, their edges) or through
  the model. Changing a tick takes the last box again with the new ticks. Invert,
  to nodes / elements, grow, shrink and boundary work on elements and nodes
  (greyed with only faces or edges ticked); the kept (named) selections hold
  elements and nodes, not faces or edges.
- Totals per kind in the Inspect tab's selection group (and on the tag when
  ticked): nodes, their count and the field's min, max and average; elements,
  their volume and the volume-weighted average; faces, their area and the
  area-weighted average of the face averages; edges, their length and the
  length-weighted average. Sizes on the undeformed mesh.
- Box, as in CAD (Ctrl+Shift+drag at any time, or the box button): left to
  right the elements wholly inside, right to left every element touched.
- Click: while armed, a click in the view takes each kind ticked under the
  cursor (the node, element, face, the face's nearest edge) by the mode; with "select" a click on a selected one takes it out.
  Esc puts the tool down.
- Lasso: drawn round what you want with the left button held, the elements
  wholly inside (the nodes inside, when ticked).
- Faces: a click on an outer face takes every face reached from it without
  crossing a feature edge (the outline's crease angle, a change of material,
  or from shell to solid, an edge of one or three faces): a fillet, a hole's wall, a flat
  side. Their elements and the nodes of the faces.
- Edge chain: a click near a feature edge takes the nodes along it, on through
  smooth turns (up to the crease angle) to a corner: a hole's rim, an edge.
- Part: a click on an element takes every shown element connected to it.
- Invert (what is shown and not selected), elements to their nodes, nodes to
  the elements with every node selected, or with any ("touching").
- Grow and shrink by one layer of neighbours; boundary: the nodes on the
  outside of the selected elements (faces no other selected element shares; a
  shell's free edges) and the elements that have them.
- Filters (the "filters" part): keep what lies in a range of x, y or z, or of
  r, theta and the axial coordinate about an X, Y or Z axis through a point
  (undeformed; an element by its centre); what the field shown puts above or
  below a value, or in its top N % (an element by its highest node, its lowest
  for "below"); one element type or material; the side facing the camera. They
  look through the selection, or through everything shown when nothing is
  selected ("select where"); in add mode what passes anywhere joins, in remove
  mode what passes leaves.
- By name: a deck element or node set, a surface (its elements and the nodes of
  its faces), every element of a type or a material; also from a right click on
  a set or surface in Groups.
- By id: a list as you would write it, "1-100, 205, 300-310"; what is not an id,
  or not in the model, is reported.
- The field's max and min over the selection with their node or element ids
  (over the selected nodes, or the selected elements' nodes; per element over
  the elements), kept up to date when the field or step changes; the probe sits
  on the max; a red ball on it, a blue one on the min, are Selection tab options
  (off by default).
- What it is: the count, the extremes with their ids, the deck sets it shares
  members with ("EHOLE 40/40").
- What is done with it: hide it, show only it, put the crop box round it (the
  view framed on what is left once cut; Ctrl+Z goes back) or the clip plane
  through its centre; its rows as CSV; its ids as `*ELSET` /
  `*NSET` lines, to the clipboard or to `<model>_<name>.inp` beside the model to
  `*INCLUDE` in a deck (a file of its own: the model's input is never
  touched); labels on it alone; its history over the steps (the Integrals
  window over the selection).
- Kept by name: a list in the tab (select, add, remove, rename, forget),
  stored as id ranges in the model's `.ccxview` and back when the model opens.
- `--select SPEC` (repeatable, in order) does the same from the command line.

## Looking at results

- Animation: mode shapes, steady-state phases, deformation cycles, step
  playback. Undeformed ghost, min / max markers. Animate swings one increment's
  displacement (0 to its value, like a scaled warp): a large rotation shows as a
  stretch there. To see a part turn, play the increments (space): each shows its
  true shape, Animate pauses on static increments while they play. A slow increment
  (a big model) leaves at least as much time again to the camera and the panels
  before the next one.
- Start at t = 0 (Settings, Display): a static run's step bar, arrow keys, Play and
  the "every step" exports get one more position before increment 1, labelled
  t = 0: the unloaded model (zero displacement) with a zero field, the legend
  keeping increment 1's range. Not for mode shapes or steady-state responses.
- Smooth steps (Settings, Display; on by default): Play and the step bar run
  between the increments of a static run. The shape is blended on the GPU (almost
  free) and the shown scalar on the CPU from the two decoded increments; the info
  reads "inc 2 -> 3, 40%". The legend's range slides from one increment's to the
  next (a locked range is kept). Drag the slider: the position follows the mouse, it stays where you let go (setting "snap to an increment on release" moves to the
  nearest increment instead); the arrow keys step whole increments. Play moves by
  time, "seconds per increment" (0.5), through "steps between increments" (8)
  sub-steps, shown as small dim ticks under the bar; a slow frame is skipped, not
  queued. The every-step export writes those sub-steps (the PNG sequence numbers
  them). In between, values are linear in the two increments: exact on the real
  increments, approximate for Mises and principals (blended, not recomputed).
  Vectors, tensors, trajectories, contact and labels stay on the
  earlier increment. Between two mode shapes of a frequency step the shapes morph
  one into the next, swinging with Animate ("Blend between mode shapes", on; a view
  aid with no physical meaning); never from a static increment into a mode shape,
  nor in steady-state steps. Element-nodal and calculator fields, a comparison
  difference or a CONTACT status show the shape blended and the field of the
  earlier increment. Off: whole increments as before.
- Probe a node or element, find by id, history of a node over all steps, path
  plots between nodes or through the wall. The Inspector pane (right, `]`) shows
  the probe on its Inspect tab: at the top what is picked and the value, the
  buttons; below it groups that fold (open or closed kept across picks): the
  field's every component, the node (position, displacement, elements on it),
  the element (material, sets, failure, mesh quality), its nodes (a click on
  one probes it), the face or edge, the selection, a `.dat`'s integration
  points; with nothing probed, the model's counts, step, field range
  and units. The status bar keeps the probe in a line. The boxes at its top
  choose what a click picks (#28), one or several at once (a node and its
  element at first): a node, an element (outlined and toned in the view), a
  face of it (its ring outlined; S-number, the deck surfaces it is on, area,
  outward normal, the field's average over it), the element's edge nearest the
  click (its nodes, length, the field at its ends and on average). Each kind
  ticked is outlined and has its group; the line at the top names a face, else
  an edge, a node, an element. The same boxes say what a selection takes (the
  Selection tab). Kept in the settings, `--pick-kind node,edge`. A node picked
  has a ball on it (only when node is ticked); an element, face or edge only
  its gold outline.
- The probe's tag in the view (#28): a small box beside what is probed, what it
  is (`node 123, element 65`, `face S2 of element 76`, `edge 484 - 531`) and the
  field's value there (over a face or edge the average), a leader line to it.
  Below them the lines of the Inspect groups ticked "on tag" (the box on each
  group's row, up to 12 lines): by default failure and mesh quality where they
  apply and the selection's count, max and min, as the old Probe window gave;
  the field's components, the node, the element, the element's nodes, a face or
  edge when asked. Read live as the step or field changes, kept inside the view,
  in pictures; dragged where it reads best. With the Inspector shown or hidden:
  for report pictures the view alone (`H`) or `--inspector 0` and the tag.
  Inspect tab "tag in view", `T`, kept in the settings, `--probe-tag 0|1`; the
  groups kept too, `--tag-groups node,element,...`.
- Selection of elements and nodes (the Inspector's Selection tab, below), highlighted,
  its max and min in the Inspect tab and on the probe's tag (balls on them when
  asked).
- Integrals of the field over a set, at every step (Integrals window: Fields >
  integrate..., right click a set in Groups, the view's context menu, or the
  probe's "integrate..." under a box selection). Over a volume (an element set,
  the selection, everything shown): the volume and the volume integral and
  average of every component and of the invariant shown, so a set's homogenised
  stress and strain <S> = (1/V) ∫ S dV, <E> likewise, come out per step as for
  an RVE. Over a surface (a deck surface, the outer faces of a set or of what is
  shown): the area, the integral and area average, and the force a stress
  carries through the faces, ∫ S n dA (n outward), or the push of a pressure
  (a scalar field or formula), -∫ p n dA. Over nodes: the sum of each component
  (reaction forces RF: the total force) and its moment about a point you give.
  Integrated with each element's shape functions and a Gauss rule exact to degree
  5, through the mid-side nodes of quadratic elements, on the undeformed shape;
  solids only (hex 8/20, wedge 6/15, tet 4/10), which covers shells, beams and
  plane elements as CalculiX expands them into the .frd. Click the plot to go to
  a step; CSV writes `<model>_integral_<set>.csv` (step, time, volume or area,
  integral and average per component). Everything is in the units shown: the
  values as the legend has them, the volume, the area and the lever of a moment
  in the length shown (MPa and mm give N mm for a volume integral of a stress,
  Pa and m give N m), the CSV naming the volume's or area's unit. A field CalculiX extrapolates from the
  Gauss points to the nodes integrates with that extrapolation's error: on the
  showcase the stress through the loaded face gives 62 241 of the 64 984 applied
  (the reaction sum and the volume average match the load to 0.01 %).
- ASME VIII-2 stress linearization along a line through the wall: membrane,
  membrane + bending, peak and total at both ends and their largest value on the
  line; bending from the components normal to the line as 5-A.4.1.2 asks, or
  from all six. Several lines in one model: "keep" in the Path window stores the
  line under a name (SCL 1, SCL 2 ... or your own), the list beside it shows a
  kept line again, "forget" drops it; they are saved with the model.
- A locked legend range keeps min / max across steps and components; the values past
  either end in grey to stand out, in the map's end colour to blend in, in a colour
  of yours, or not drawn at all. Fifteen colour maps (Fast, cool-warm, viridis,
  turbo, cividis, plasma, inferno, black body, Kindlmann, heat, warm, cool, rainbow
  and its desaturated form, jet); a white box behind the legend for a page.
- A title block in a corner of the view (Settings > Display, or the Title block... button there),
  so pictures and videos carry it: the deck's heading, the result file, the solver
  and its version, the analysis of the step shown (static, frequency, buckling,
  heat transfer ... from the deck, else the .frd header), the step with its
  increment and time or its mode and frequency, the deformation scale, the units,
  the user and the date (today's, or when the solver wrote the file), and up to
  three free lines (project, company, checked by). A line without data is left
  out. Dragged anywhere like the legend; a right click on it picks its lines.
  The boxes make a text, shown below them in the same window, that may be edited
  by hand with the keyboard: one line per row, "Label: value" (the part before
  the first ": " is the label column; a line without one spans the block), with
  placeholders filled in every frame, so the step, the scale or the date stay live
  after an edit: {title} {file} {path} {solver} {analysis} {step} {step_no}
  {increment} {time} {mode} {freq} {factor} {scale} {units} {field} {component}
  {unit} {user} {host} {date} {date_file} {time_now}. A line whose placeholders
  all come out empty is left out (as with the boxes); an unknown {name} stays as
  typed, `{{` writes a brace. Once typed in, the boxes leave the text alone until
  "reset to the boxes". The date is written as chosen from a list (2026-10-09,
  09.10.2026, 09/10/2026, 10/09/2026, 9 Oct 2026, October 9, 2026, each with or
  without the time), or in a format of its own in one placeholder:
  {date:%d.%m.%Y %H:%M} (strftime codes; %-d, %-m, %-H without the leading zero).
  The text and the date format are kept in the settings.
- Numbers that hold still in an animation: the title block's numbers keep their
  width and their place while the steps play or a video or PNG sequence is made.
  Its digits are drawn in cells of one width (tabular figures: the font's widest
  digit, each digit centred in its cell, as are a sign before a number and the
  spaces padding one), so numbers of the same length cover the same pixels; the
  legend's numbers are drawn the same way. Without any typing the changing numbers
  already have one width over the whole file: the step, increment and mode numbers
  padded with spaces to the largest of them, the time and the frequency with the
  decimals the most precise of them needs (time 0.5, 1.25 ... writes 0.50, 1.25),
  the scale with four digits (x0.3288, x12.50). A number placeholder also takes a
  format of its own after a colon: a picture, `{time:000.000}` (a '0' per digit,
  padded with zeros, the decimals fixed), `{time:###.000}` (a '#' pads with a
  space, and leaves room for a minus), `{step_no:00}`, `{scale:0.00}`, `{freq:+0.0}`
  (a sign always); or printf style, `{time:%8.3f}`, `{factor:%.4e}`, `{mode:%3d}`
  (f, e, g or d only, width and decimals of at most two digits; anything else is
  left as typed). A number too wide for its picture is written whole. {step} and
  {scale} format their first number (the step number; the factor in
  "x1.5 (auto)"); placeholders without a number ({file}, {analysis} ...) ignore a
  number format, and the dates keep their strftime formats.
- The top bar holds what is used all the time: deformation on / off and its scale
  (auto and multiples of it, true scale), animation, fit, all symbol layers in
  one box, the colour map and bands, the field and its component, the standard
  views, orthographic, the label kinds. The bar is yours to arrange: right-click it
  (an item or the empty part) for "Customize toolbar...", "Remove <item>" and "Reset
  toolbar". The Customize window lists the items in order with up / down / remove,
  adds a gap or a row break, and finds any setting or action by search to put at the
  end of the bar (the search's "pin" does the same). A row that is wider than the
  window puts the rest into a "»" list at its end. The list is the `toolbar_pins`
  setting (empty: the bar as shipped).
- Compare two runs (A minus B).
- The clip plane can be put through a node (along the chosen axis), or through three nodes at any angle:
  the centre and radius of the circle they make are marked in the view and printed in the panel (View >
  Clip & crop, copy), so three nodes on a hole edge give the hole's centre and a cut across it. Nodes are
  typed by their file id or picked with a click; the plane is kept in the model's view file. "cut edges"
  draws the element edges on the filled cut (ParaView's Surface With Edges), "invert" keeps the other side.
- Clip plane with the cut filled, crop box, mirror symmetry, cyclic symmetry,
  replicate (rows of copies of a periodic model).
- Labels on the model (Fields > Labels), any mix at once: node or element ids, the field's value at
  nodes or per element, the names of sets, surfaces, couplings and materials, loads
  with their values, supports with their held DOFs, the value or the number of every
  Gauss point drawn, the field's extremes (the n smallest and largest, with the Min / max
  balls at them). Drawn by the GPU at their own
  size, hidden by the model where it is in front, thinned to a spacing nearest
  first with the count shown; size, colours and spacing to taste; the selection
  or the probed element only.
- Labels moved by hand: drag a label on the model to where it reads best (the
  press is the label's, not the camera's). It keeps that pixel offset from its
  point, so it stays by its point through zoom and turn, with a leader line from
  the point to it; it is never thinned away, the others keep clear of it, and it is
  drawn in front of the faces (it still leaves the screen when its point is behind
  the model). Right-click it: Reset label; Fields > Labels: Reset moved labels.
  Kept per model in the post-processing file by a key that does not change with
  the view: node 940, elem 12, gp 12:3 (element : point), min 1, max 2 (the
  rank), measure 1, set EHOLE (sets and surfaces by name), link and material by
  name (a link without one by its reference node), load and support by the node,
  or element and face, they sit at and what they are ("940 dof 2", "12.3 p",
  "17 UX", "body 1", "bolt 7"). A key no label has any more (after a renumbering)
  does nothing. `--label-offset KIND:ID:DX,DY` moves one from the command line.
- Measurements as labels: the distance between two nodes with its dx dy dz, the
  angle at the middle one of three, the circle through three (radius, centre and
  the normal of its plane; three nodes on a hole give the hole's radius). Started
  from the probe's "measure" row, the right-click menu on a node, or the
  Inspector's Measure tab (also View or Fields > Labels: Measurements...); the next clicks give the other
  nodes, the status bar says which, Esc cancels. Each has two values: on the
  undeformed mesh, and deformed by the step's displacement at true scale, whatever
  the scale on screen. The label reads "d 80.0771 -> 80.0696 mm" (undeformed ->
  deformed), or one of them with its parts ("d 80.0771 mm (dx 80.0617 dy -1.5692
  dz 0)", "113.623 deg", "R 20 mm (c 0, 0, 5)"), as the tab chooses; a step
  without displacement gives the one value. Their lines (the segment, the legs and
  an arc, the circle and a cross at its centre) move with the shape as drawn. The
  window lists both values of each, deletes one or all, copies them as text and
  saves `<model>_measurements.csv`. Kept by node id: a reload keeps them, another
  model clears them, the post-processing file brings them back.
- A right-click menu with what fits where you click: the element and node under
  the cursor, the box selection, the view. Hide an element, a material, an
  element type or a set, or show only it; hide or isolate a selection; show all.
- Free flight (G) through the model; the eye can cut what lies just ahead of it
  (the cut filled) or hide whole elements there, to see inside.
- Convergence plot from `.sta` / `.cvg`.
- Groups by element type, material and set; named sets and surfaces from the
  deck, highlighted on the model (node sets, surfaces and couplings: ticked).
  Every element type, material, group and element set shows and hides the same
  way: the eye before its name (or a click on the name), dimmed while hidden;
  "show all" / "hide all" over a list. An element set also has "only": the sets
  marked so are shown and nothing else (several: together; none marked: no such
  filter); "show every set" clears the marks and the hidden sets. `--set NAME`
  marks one "only", `--hide-set NAME` hides one; the view file keeps both
  (`elsets_on`, `elsets_hidden`, as before the eye replaced the tick).
- Visibility rules: an element is drawn when it passes every filter at once --
  its type, material and group are shown, it is in a set marked "only" (if any
  is), it is in no hidden set, it is not hidden by hand (right-click menu,
  Selection: hide, isolate), *MODEL CHANGE has not taken it out in the step on
  screen, and it lies inside the crop box when that is on; the clip plane then
  cuts what is drawn. So hiding wins: a set marked "only" and hidden shows
  nothing, a material hidden stays hidden inside an "only" set. The right-click
  menu's hide / only act on the same switches as the panel (a material, an
  element type, a set: "only" on a set marks it "only", it no longer hides the
  rest by hand), so the panel always shows what is hidden; elements hidden by
  hand are counted at the top of Groups. Show all (there, and in the right-click
  menu whenever anything is hidden) brings back every element: types,
  materials, groups, element sets' "only" and hidden, cgx sets, hidden by hand.
  It leaves the crop box, the clip plane, *MODEL CHANGE and the highlights,
  which have their own switches. Labels go everywhere, on the selection only or
  on the probed element only: one of the three (Fields > Labels).
- Imported geometry (#23): parts of the assembly that were not analysed (a pin, a
  clamp, the housing) added from STL files for a picture of the whole: Groups >
  Imported geometry > Import STL..., a `.stl` dropped
  on the window (with the model, or after it when both are dropped together),
  Open... with a model open, or `--stl`. The Import dialogs show STL files only
  (the system's dialog starts on the STL filter); a file that cannot be read says
  why in the status bar and the Messages window. Each file is a layer with a box to show or hide it, its
  colour, an opacity slider (see-through: the results show behind it, blended over
  the model, back faces then front faces; see-through layers drawn back to front
  by the distance of their boxes' centres from the eye, so a near one blends over
  a far one) and a unit scale (x0.001 .. x1000, for a file
  in metres beside a model in mm). Lit like the faces when Shading is on, with its
  outline at the model's crease angle while Outline is on, cut by the clip plane,
  in the PNG and the videos, taken in by Fit. It never moves with the
  deformation, is not on the mirror and replicate copies, and the probe passes
  through it; but the view takes it as the model: turning about the cursor,
  zooming to the cursor, centre here (middle click, C), look at the face (N) and box
  zoom aim at the layer under the cursor when it is nearer than the model, and the
  right-click menu on it can hide it. The layers belong to the model: a reload keeps them, opening another
  model clears them, and the post-processing file brings them back the next time
  the model opens (a file that is gone is left out, with a message).

### Studio look

Render view is the master switch (the "Render" box in the top bar's second row, key V,
the Render tab, `--render-view on|off`, settings key render_view,
on by default). On, the faces and the backdrop follow the settings below. Off, the view is
the plain one: flat or headlight light (the Lighting list, settings key plain_shading), the
background colour of Settings > Background, no floor, shadows, ambient occlusion or smooth normals.
The settings are not changed by the switch, only not used. The little arrow beside the box
opens a list with Floor, Shadows, Ambient occlusion, the Backdrop and Render image. On a
software renderer a model of over 2 million skin triangles opens with it off for that
session (a message says so; the ini keeps your choice). Render image opens the Export
picture window with Rendered picked (see Export). Exports follow the screen unless the
Export picture's settings say otherwise.

The Lighting list (the Render tab) has three settings: flat (exact
colours, as in the legend), headlight (the older shading, a light at the eye) and studio.
Studio lights the faces with a physically based model under a studio rig that follows
the camera, and keeps the colours of a field close to the legend on faces turned to the
eye. Normals are smoothed across the skin with sharp edges kept (angles over 40
degrees). Ambient occlusion darkens creases and corners from the depth buffer, at half
resolution, about 1-2 ms on a GPU; it is skipped while the view moves on a software
renderer (the Render tab's "also while moving" asks for it anyway, never on a
software renderer). With faces coloured by material, each material of the deck takes a
look from a set of presets: Steel, Stainless steel, Cast iron, Aluminium, Titanium,
Copper, Brass, Magnesium, Concrete, Glass, Ceramic, Wood, CFRP, GFRP, Plastic, Rubber,
Painted and a neutral default. The preset is guessed from the material's name or, failing
that, its E, nu and rho read in any consistent unit system; the guess only picks how a part
looks. Choose another per material name in the Render tab ("Show materials" sets
faces by material in the studio); the choices are kept in the ini by name and apply to
every model. Settings keys: look (0 headlight, 1 studio), look_ao, look_ao_strength,
look_ao_radius, look_ao_moving, look_smooth, look_exposure, look_mats
("STEEL=Stainless steel;ALU=Aluminium"). `--look flat|headlight|studio` sets the light.

The Backdrop list (the Render tab) picks the view's background: plain
(the colour of the white / grey / black buttons and the picker), the gradients of Abaqus
and ANSYS, a studio vignette (the default) or white. A gradient is dithered against
banding; the studio's reflections take a little of its colours. A picture exported with a
transparent background leaves the backdrop out. Settings key bg_mode (0 plain .. 4 white); `--background
plain|abaqus|ansys|studio|white`.

The floor (Render tab, "Floor"; key look_floor, `--opt look_floor=0` to leave it out)
is a horizontal plane under the model (the up axis is Z or Y as the turntable's), a touch
lighter than a dark backdrop, fading out radially into it so it has no visible edge, and not
drawn when the eye is below it. It carries a soft contact shadow: the faces seen from below
into a small depth map, turned once into a shadow (a tight ring of taps for what touches the
floor, a wide faint one for what hovers over it). It does not depend on the camera, so it is
kept until the shape, the scale, the step or the cut changes.

Shadows (Render tab, "Shadows"; key look_shadow, `--opt look_shadow=0`): the key light
follows the camera, so its shadow map is drawn every frame, an orthographic depth pass of the
faces (the copies too) from the light, fitted to the model's bounding sphere, 2048 x 2048 (1024 on
a software renderer). The key light term of the faces is shadowed, with a slope-scaled bias, a
normal offset and eight rotated taps on a bilinear comparison (a soft edge), and the floor takes
the model's shadow in the key direction on top of the contact shadow. About one more pass over the
faces: cheap on a GPU, a third of the frame on a software renderer with a million elements, where
it is also skipped while the view moves. The key light's direction can be offset a little
(cv_draw.light_jitter) for soft shadows by accumulation.
A Rendered picture (the Export picture window's Quality; the Render tab's and the top bar's
Render image open that window with it picked; samples 16 / 64 / 256, key render_samples) is a
still by progressive accumulation, no path tracer: for N frames the scene alone (no UI)
is drawn offscreen with the camera moved by a sub-pixel (Halton 2,3, so edges are
antialiased), the ambient occlusion noise turned and the key light's direction nudged,
each sample joins a float average (RGBA32F, RGBA16F where 32F cannot be rendered to) and
the window shows the average with "rendering 23/64" in the status. On the last frame the
overlays the picture includes (legend, axes, title block) are drawn over the average and the
view is saved as a PNG through the Save dialog. Esc or any move of the camera stops it and
puts the view back. A playing animation (the swing, the steps) holds on its frame while the
samples are taken, so they do not smear it, and goes on after. `--render N out.png` renders N samples after the load (waiting as --shot does), writes
the view to out.png and quits; it always renders the render view, without the overlays. A
rendered picture is opaque: a transparent background is not applied to it.

## Post-processing kept with the model

What is set up for a model is kept in a small file beside it, `model.ccxview`
for `model.frd` (a deck opened alone: beside the `.inp`), and comes back the
next time the model is opened ("restored model.ccxview" in the status bar): the
view (camera, step, field and component, a formula, failure or mesh field,
per-element, coordinates, deformation, locked range, clip, crop, mirror,
replicate, cyclic, layers, colour map and bands), units, groups switched off,
element sets ticked and hidden, node sets and surfaces ticked, the element sets'
opacities and the ties and contact pairs drawn, elements hidden by hand, the path and the history node, the kept linearization lines, the
comparison run, the imported STL files (each with its look; the path relative to
the model's folder when the file lies in it, so the folder can move), the
measurements, the named selections, the labels and the symbols. It is written a moment after a change
(not while dragging the camera, not while a file loads), before another file
opens and at quit; only when something changed, so opening a model to look at it
leaves no file behind. Reload and Watch file keep it all: what a reload starts afresh
(sets, paths, kept lines, named selections) is read back from the file.

ccxview never writes the solver's files (a `.frd` may still be being written).
A file from an older run, or one edited by hand, is read for what still fits
(sets, nodes and fields that are gone are skipped). Export > File > Forget
post-processing deletes it and opens the model afresh; `--no-sidecar` leaves it
alone for one run, `sidecar = 0` in `ccxview.ini` (or `--opt sidecar=0`) for good.
The browser version keeps none. The keys are listed in [usage.md](usage.md).

## cgx geometry

A `.fbd` shows its points, lines, surfaces and sets. Scripts are evaluated by cgx
when it is installed; the mesh `ELTY` asks for is made even without cgx for
lines, 4-sided surfaces and 6-sided bodies (mapped HE8/HE20, QU4/QU8, TR3/TR6,
BE2/BE3).

## Export

PNG of the view (quick or rendered, with a transparent or white background when asked), MP4 video or PNG
sequence of a deformation cycle or of every step, CSV, VTK for ParaView (also every increment at once as .vtu files with a .pvd: the Export tab's "All steps (ParaView)", `--export pvd`; all nodal fields, time per increment, Warp By Vector works on DISP). It runs one increment per frame behind a centred progress box (increment k of n, the file, Cancel or Esc, which deletes what was written; the rest of the window is blocked meanwhile), and a
view file to reproduce a picture later. All
available from the command line for scripting ([usage.md](usage.md)).

One Export picture window (the Export tab's "Export picture...", the command palette, the
Render tab's and the top bar's Render image) sets how the PNG of the view is taken, and its
"Save picture..." takes it:

- Quality: Quick (the view as drawn on screen) or Rendered (the accumulation above, 16 / 64 /
  256 samples).
- Look: as shown, the render view (with its own Floor, Shadows, Ambient occlusion and
  Backdrop) or the plain view.
- Background: as shown, transparent (Quick only: the model and the overlays alone) or white.
- Include: Legend, Axes, Title block, Probe tag and labels, Min / max markers. Each is kept
  when the view shows it; unticked, it is left out. Ticking never adds what the view hides.

These settings change the picture only: the view is set to them for a few frames with the
window out of the way, read back, and put back as it was. They are kept in the ini (keys
pic_quality, pic_look, pic_floor, pic_shadow, pic_ao, pic_backdrop, pic_bg, pic_legend,
pic_axes, pic_title, pic_tags, pic_markers); the defaults give the picture as on screen.
Ctrl+E (and the Export tab's "Save", the menu's "Save a picture") takes it at once with them.
`--shot` and `--render` do not use them.

The picture is taken, then the system's Save dialog asks where they go, offering `<model>_stepN.png` beside the model;
Cancel saves nothing. Where there is no such dialog (Linux, which has the portal's Open
only; the web, which downloads; scripted runs) the picture goes beside the model as
before. A playing animation holds on its frame while a picture is taken. The status
bar's "saved <file>" (any export: pictures, videos, CSV, reports) is a link: a click opens
the file with the system's app for it; it stays 15 s, and while the mouse is on it, and
the same line in Messages opens it too.

## FEMaster results

`.frd` files from FEMaster (`1CFEMAST`) read like CalculiX's, with these differences
handled at load. Tensors (STRESS, TOSTRAIN, STRPOS, STRMID, STRNEG, STRREAL ...) are
written XX YY ZZ YZ ZX XY; ccxview reorders names and values to XX YY ZZ XY YZ ZX,
so von Mises and principal values work as usual. Six-component DISP / FORC
(D1..D6, F1..F6) offer `|DISP|` / `|FORC|` over the first three components; D4..D6 and
F4..F6 (rotations, moments) show without a unit. SHR (NXX NYY NXY MXX MYY MXY QX QY)
is an ordinary field in force/length and moment/length. DISPREAL / DISPIMAG drive the
deformation and the harmonic animation like DISP / DISPI. The solver code shows in the
Inspector and the status bar. Element-nodal records are not read.

## The left panel: tabs and Settings

The left panel is five tabs under the search box, like the Inspector's: **Model**
(Layers, Groups and sets, the deck's symbols, imported geometry), **Results** (the
Fields tree with its options, Calculated, Failure, Mesh quality, the .dat fields,
Contact, Labels), **View** (Look from, Camera, Clip & crop, Copies = mirror, replicate
and cyclic symmetry, Colours & legend, Symbol sizes), **Render** (the studio look,
light, backdrop, ambient occlusion, a still image) and **Export** (pictures, animations,
data, the view state, and the File group: compare, watch, reload). Sections inside a tab
fold and open as they were left; the tab shown is kept (`panel_tab` in the settings,
`--tab model|results|view|render|export`). Sections that do not apply are not there: the
deck's symbols without a deck, Contact without a contact pair or .cel, the .dat's options
without a .dat; Imported geometry is just its "Import STL..." button until a file is loaded.
What the top bar already has (colour map, bands, lock range, orthographic, the deform
scale and the field and component lists) is not repeated in the panel; the legend rows
the bar lacks (range, reverse, greyscale, number format) stay.

The gear at the end of the tab strip (or "Settings..." in the search) opens the
**Settings** window for what is set once: Interface (theme, font, pixel font, UI size,
tooltips), Display (fps limit, gizmo style / size / opacity, title block and its window), Background (the
plain colour used when the Render view is off), Mouse (rotate about and zoom toward the
cursor, invert the wheel, show the rotation centre), the 3D mouse, and Keys and mouse
(the controls in words). `--settings` opens it at start. With every item removed from the
top bar, a "Customize" button stays in the empty bar (right-click it: Reset toolbar).
Icon rail (Settings > Interface, on by default; key `ui_rail`, 0 for the text strip as before):
the tabs as icons drawn in lines (crisp at any UI size) in a thin strip at the window's left
edge, its own card with floating panels: Model, Results, View, Render, Export, and at its foot
Search (the command palette, or the panel's box with the palette off) and Settings. The open
tab is filled in the accent colour; a click on it hides the panel (the view grows; `scene_on`
kept), any icon opens the panel on its tab; with the panel hidden the tab's icon stays in the
accent. Ctrl+1..5 pick a tab. With the rail the panel shows the tab's name, small, where the
strip was. Field picker (on by default; key `ui_field_picker`, 0 for the two lists as before):
the top bar's field and component as one button, "STRESS › von Mises"; its list has a search
box, the step's fields beside the browsed field's components (the shown one in the accent),
or, typed, the matching components of every field (fuzzy, as the search). Click or Enter
picks and closes, arrows move, Esc closes, the wheel over the button steps the component.
It picks as the two lists did (a stress group or shell pair opens its node in Fields). The
bar ids `tb:field` and `tb:comp` both mean the picker (one is drawn). `--field-picker [query]`
opens it at start.
Glass panels (Settings > Interface, on by default; `--glass [alpha]`, `--opt ui_glass=0` for the solid panels as before): the 3D view also behind the panels, seen through them at an opacity slider; the model stays framed in the free area, exports are as without. With glass, the panels' fields (edit boxes, combos, check boxes, sliders, the search box), buttons and headers (section headers, the tab strip) have their own opacity sliders (defaults 0.6, 1 solid, 0.5); hovered and pressed ones stay more solid, and a light theme's never go below 0.45 (its panels below 0.85) so dim labels stay legible. Combos' lists, menus and floating windows stay opaque. Floating panels (on by default, only with glass): the panes become rounded cards with a gap round each, the view seen in the gaps; their inner edges still drag the panes' widths. Keys: ui_glass, ui_glass_alpha, ui_glass_boxes, ui_glass_buttons, ui_glass_headers, ui_float.

## Search

**Command palette** (Ctrl+K or Ctrl+Shift+P, as in VS Code): a box in the upper middle of the
window, over everything, the cursor in it. Typing filters every setting and action with the
search below; each row shows the label (the typed words marked), where the panel has it
(dim, at the right), and its state: a switch for on / off, the value for a list or number.
Up / Down (wrapping), PageUp / PageDown and the mouse select; Enter runs the selected one:
a switch flips, an action runs, a go-to opens its place; a list or number goes to its place,
and while selected shows its live control under the row. Ctrl+Enter: the same, the palette
stays open (to flip several). Alt+Enter or the row's "pin": on / off the top bar. Esc or a
click beside it closes it; while it is up no key reaches the 3D view. Empty, it lists the
recently used features, then suggestions (open, export image, render, fit, find, settings;
without a model: open, settings, theme, keys, about). `--palette [query]` opens it at start.
Setting "Command palette (Ctrl+K in the middle)" (Settings > Interface, key `ui_palette`,
on by default); off, Ctrl+K focuses the panel's box below as before.

The box at the top of the left panel (Ctrl+K from anywhere with the palette off) finds every setting and
action by its label, a synonym or its help text ("backdrop", "transparency",
"screenshot"; typos and word order do not matter). The results replace the
sections: each shows the live control (tick it, pick, drag it right there), where the
panel has it ("View > Clip & crop", dim, underlined under the mouse), and a "pin" at the
end of the control's row that puts it on the top bar. Click the path, or
press Enter for the first result, to jump to it in the panel: the section opens,
scrolls into view and flashes. Empty and focused, the box lists the last features
used. The pinned bar (`toolbar_pins`) and recent list (`cmd_recent`) are kept in the
settings file. The table behind it is `src/app_cmds.c`: a new control in a panel
gets a line there.

## Settings and crashes

Settings (in sections in `ccxview.ini`, beside the executable), open panel
sections, window size and recent files are remembered. Should the viewer itself
crash, it writes `ccxview-crash.txt` (beside it, else in the temp folder) with
the version, the stack and the last log lines; attach it to an issue.

## The corner gizmo and the view cube

The gizmo in the corner of the view (bottom-left until you move it) has a **style**:
the axes, the view cube (the default), the axes with the cube, Blender-like balls, or
off. Settings > Display > Gizmo, the right-click menu on the gizmo, or `gizmo_style`
in the search; ini `gizmo_style`, `--opt gizmo_style=cube`. Its **size** (0.5 to 2.5)
and **opacity** (0.2 to 1, default 1: solid) apply to every style.

**The cube** is a real 3D solid, chamfered, drawn with its own little GL pass: the six
faces carry their names (Front, Back, Left, Right, Top, Bottom) printed on them, so a
name tilts and foreshortens with its face and the faces turned away are hidden. The
names follow the model's up axis, are upright when you look at their face, and Top and
Bottom read upright from the Front. X faces are soft red, Y green, Z blue as on the
axes; edges and corners are darker, the part under the mouse is lit. Click a face to
look straight at it, an edge to look from between two faces, a corner from between three:
26 views, the zoom and centre kept. A small X, Y, Z triad stands beside it (Settings >
Display > Cube: axes triad, ini `gizmo_cube_axes`).
**Drag on the cube** (or the balls) to turn the model, as a drag in the view does; a
click without moving is the click above. To **move the gizmo** drag its grip (the dots
at its lower left) or Shift+drag anywhere on it; the axes style moves by a drag
anywhere, as before. Round the cube: arrows turn the view 90 degrees left or right
(about the model's up axis, or the screen's vertical in free rotation) and roll it
90 degrees either way; a Home button goes to the model's home view. They are faint
until the mouse is over the gizmo.
**Balls**: coloured balls with a letter for +X, +Y, +Z and hollow dark ones for the
negative ends, drawn far to near; click a ball to look from that side, drag to turn.
**Axes + cube**: the cube smaller, the positive axes standing out of it.

**Right-click the gizmo** for its menu: the style, size and opacity, Perspective or
Orthographic, the standard views, **Set current view as home** and **Home** (the home
view is kept per model in its `.ccxview` file; none set: the iso view fitted), and
**Reset position**. Old settings: `view_cube=1` in the ini is read as the cube; the
"Gizmo shown" switch (`axes`, ini `hide_axes`) still hides it whatever the style.
