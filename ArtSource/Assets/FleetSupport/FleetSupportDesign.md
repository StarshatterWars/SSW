# Terellian fleet support ships

| Hull | Role | Visual changes | Service rule |
|---|---|---|---|
| IM3500 Repair Tender | Fleet workshop and spares carrier | Uparmored IM3500 hull, inset armour panels, yellow service markers and an outboard docking collar | Repair starts only with both ships linked at an aligned collar. Use the receiving ship's onboard spares first, then the tender's stock and the existing factory and freight shortage flow. |
| IM1906 Fleet Fueller | Bulk liquid replenishment | Existing dedicated tanker hull, external transfer manifold, hose stowage and light defensive guns | Keep fuel in separate liquid tanks. Transfer only while docked, within the receiving ship's capacity. |
| Akbhar-class Medical Frigate | Fleet hospital and casualty evacuation | Berents conversion with a patient-transfer collar, sealed treatment modules, and distinct high-visibility medical markings | Allocate triage, surgery, recovery and isolation space. Give transfer traffic priority at the collar. |

The repair tender supports non-catastrophic damage and field-repairable assemblies. Destroyed hulls, breached primary structure beyond field limits, and components flagged as shipyard-only still need a yard. Define the catastrophic-damage threshold in the repair policy before creating the tender orders.

The tender Blender master and FBX preserve the IM3500 donor origin and source units. The visual collar is a mounting reference for the future docking socket, alignment checks, and animation.