# Equipment icons

`equipment.png` / `equipment.dds`: 25 icons of 32x32 px in a 6x5 atlas (uncompressed RGBA DDS).
Generated with PixelLab (`create_1_direction_object`, 32 px, 10 colours); concepts in `doc/15_equipment_icons_concept.md`.

Order: guns (pulse, pulse II, scatter, autocannon, railgun, mortar... see `iconOf` in
`conqueststation.cpp`), rockets 8-13, reactors 14-16, shields 17-20, thrusters 21-23, rocket launcher 24.
The tier is not in the art: `ConquestStation::icon` draws it as a Roman numeral badge on the icon's corner (Mk of gear, tier of a rocket).
