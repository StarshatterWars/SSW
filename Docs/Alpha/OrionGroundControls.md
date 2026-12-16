# Orion ground controls

| Action | Keyboard and mouse |
|---|---|
| Walk or run | Move with WASD. Caps Lock switches gait. Walk is the default. |
| Adjust pace | Press - or = for 10% steps between 70% and 120% of normal walking or running speed. |
| Sprint forward | Hold left Shift or toggle right Shift. |
| Crouch | Hold left Ctrl or toggle right Ctrl. Headroom is required to stand up. |
| Lie down or get up | Press P from a standstill on clear ground. This is a stationary pose. Press P again to stand. |
| Lean left or right | Hold Z or C. |
| Look independently | Hold left Alt while moving the mouse. Release to recenter. |
| Switch view or shoulder | V changes perspective. Q switches shoulder. B looks behind. |
| Interact | E. The wheel remains available for choices and camera zoom. |

When stamina reaches zero, the pilot walks until stamina recovers to 15%. These bindings and thresholds are SSW design choices.

## Regression check

Run Orion.GaitReview in an isolated Entry world with -game and -GaitShots. Check the crouched passage beneath the beam, the return to standing, the lean and prone side views, and the final pace and sprint transitions. Check rotating support motion and stamina separately with Starshatter.Presentation.Orion.WalkCamera.
