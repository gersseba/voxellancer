# Faction emblems

One 64x64 px emblem per major faction (`<faction>.png`) and the 3x3 atlas `emblems.dds` the game loads
(uncompressed RGBA). Sub factions fly the emblem of their major faction; the player and unowned bases have none.

Do not edit the images: `tools/faction-emblems.py` draws them in the faction's ship colors from
`data/campaign/factions.ini`. Run it again after changing a design or a color, with `--sheet out.png` for a
review sheet that also shows the sizes the map uses.

Every emblem is a free-standing mark of a few flat parts in the three faction colors, without shading, frame or
background. A thin dark edge separates the parts and keeps the mark readable in front of a bright planet. All nine
silhouettes differ, so emblems can be told apart by shape as well as by color.

| Emblem | Shows |
|---|---|
| `federation` | compass star breaking through a hoop, like the hoops on its hulls |
| `alliance` | miner's pick |
| `union` | ring molecule, open at three corners, around its core |
| `kingdom` | crown over two chevrons of armour |
| `trade_federation` | three stacked containers |
| `bounty_hunters` | blade through a gun sight |
| `rogues` | skull, half bone and half plating, with a violet eye |
| `syndicate` | two fangs under narrowed eyes |
| `ashen` | abstract: three embers turning around nothing |

Atlas order, left to right and top to bottom, is the order of the table; `FactionEmblems::tile` in
`src/campaign/conquest/ui/factionemblems.cpp` uses the same one.
