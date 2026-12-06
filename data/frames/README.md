# Built-in frame styles

One file per frame style, `<id>.json`; its finish is `data/finishes/<finish>.json`. Adding a style
is adding a file: `cs::doc::load_library` (libs/doc/include/cs/doc/library.hpp) finds every
`*.json` here and describes the format. Lengths are metres; colours linear Rec. 709; roughness is
GGX perceptual roughness.

A profile is the moulding's cross-section in a unit square, scaled by `width_m` and `depth_m`:
x from the sight edge (0) to the outer edge (1), y from the wall (0) to the front (1), points
counter-clockwise.

Basis, as in ADR 0003: **[B]** derived from measurements through a model, **[C]** an educated
guess, to be replaced when measurements are found.

| Style | Width | Depth | Rebate or gap | Finish | Basis |
| --- | --- | --- | --- | --- | --- |
| `gilt-cassetta` | 10 cm | 5 cm | rebate 5 mm | `frame-oil-gilt` | ADR 0003 sizes, typical; profile [C] |
| `dutch-ebonised-reverse` | 9 cm | 5 cm | rebate 5 mm | `frame-ebonised` | ADR 0003 sizes; profile [C] |
| `nineteenth-century-hollow-gilt` | 10 cm | 6 cm | rebate 5 mm | `frame-burnished-gilt` | ADR 0003 sizes; profile [C] |
| `modern-oak-strip` | 2 cm | 4 cm | rebate 5 mm | `frame-oak` | ADR 0003 sizes; profile [C] |
| `floater` | 1.5 cm | 4.5 cm | gap 1 cm | `frame-black-matte` | ADR 0003 gap; width, depth and profile [C] |
| `works-on-paper` | 2 cm | 2.5 cm | rebate 5 mm | `frame-aluminium` | ADR 0003 width and mat; depth and profile [C] |

The rebate (5 mm) is within ADR 0003's 5 to 10 mm. `works-on-paper` comes with a mat (border 8 cm,
bottom 1.5 cm wider, window overlapping the work by 4 mm, colour off-white museum board
(0.82, 0.80, 0.74) [C]) and anti-reflective glass, as ADR 0003 lists.

## Finishes

| Finish | Albedo | Roughness | Metalness | Basis |
| --- | --- | --- | --- | --- |
| `frame-oil-gilt` | gold F0 (1.0, 0.773, 0.307) | 0.29 | 1 | ADR 0003 gold F0 and oil-gilt roughness [C]; red clamped from 1.059 to 1 |
| `frame-burnished-gilt` | gold F0 (1.0, 0.773, 0.307) | 0.21 | 1 | ADR 0003 burnished roughness [C]; red clamped as above |
| `frame-ebonised` | (0.03, 0.025, 0.02) | 0.3 | 0 | [C] black-stained, shellacked wood |
| `frame-oak` | (0.45, 0.28, 0.13) | 0.55 | 0 | [C] oiled oak |
| `frame-black-matte` | (0.035, 0.035, 0.035) | 0.6 | 0 | [C] matte black lacquer |
| `frame-aluminium` | F0 (0.912, 0.914, 0.92) | 0.35 | 1 | physicallybased.info aluminium F0 [B]; satin roughness [C] |

Loading refuses an albedo channel outside [0, 1]. ADR 0003's gold F0 has a red channel of 1.059,
outside that range, so its red is 1 here.
