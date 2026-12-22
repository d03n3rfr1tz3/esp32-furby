# Printed base

Replaces the original battery compartment and houses components such as the Qi receiver
([HW-D10](../docs/FSD.md#hw-d10--printed-base)).

> **The dimensions are placeholders.** Nothing here has been measured on the original part yet. Fill
> in [hardware.md §8](../docs/hardware.md#8-base) first, then update the parameters, then print the
> fit gauge — and only then the base.

| File | What it is |
| --- | --- |
| `base.part` | Source of the base, parametric; every unmeasured size is labelled `PLACEHOLDER` |
| `gauge.part` | Source of the fit gauge: a 6 mm slice around the ledge, derived from `base.part` |
| `main.asm` | Shows both side by side |
| `base.step` | The base for Fusion 360 — a solid without parameters or history |

The sources are Partdown, the format of the 3D Builds editor on claude.ai, which also exports the
gauge as STL. `base.step` is an export: regenerate it whenever `base.part` changes.

**Axes:** origin at the centre of the underside, Z up, beak side toward −Y (marked `FRONT` inside).
**Printing:** underside on the bed, no supports, PETG because the Qi coil gives off heat.
