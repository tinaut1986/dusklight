# Web guide

A page the game serves to the browsers of the local network: the map of Hyrule with Link on it, what is still to be
found, the dungeons by floors, the caves and houses from inside, and the inventory. It is this fork's own; the idea and
the look come from the one in the owner's port of The Minish Cap for 3DS.

**Settings → Interface → Web Guide** turns it on (off by default). While it is on, the setting shows the address to
write in the browser of a phone, a tablet or a computer, such as `192.168.1.20:8085`.

- The page only shows things: the server answers `GET` and nothing a browser sends changes the game. It has no
  password, so anyone on the same network can open it.
- The port is 8085, or the next free one up to 8089. Not 8080: Steam uses it on a Steam Deck with developer tools.
- Everything of the game comes from the player's own disc while playing: maps, places, names and pictures. Nothing of
  it is in this repository, and none may be added.
- The places are those of the disc's own object lists: chests, items lying about, Poes, golden bugs and golden wolves.
  What characters, shops and minigames give is not among them (7 of the 45 pieces of heart).

## Parts

| File | What it is |
|---|---|
| `src/dusk/web_guide/web_guide.cpp` | The server (`borealis::net`), polled once a frame, and what it reads of the save. |
| `src/dusk/web_guide/guide_data.cpp` | Reads the disc and writes the page's data. Uses nothing of the game's code. |
| `src/dusk/web_guide/local_address.cpp` | This machine's address, for the setting. |
| `res/web/guide.html` | The page, in one file and without anything from outside. English and Spanish. |
| `tools/web_guide/` | The reader alone, and a server with a made-up save to work on the page. |

The disc is read once (150 MB, some seconds on a thread of its own) when the first browser comes, and again if the
language of the game changes.

## What is served

| Path | Content |
|---|---|
| `/` | The page |
| `/data` | JSON, below. 503 while the disc is being read |
| `/icons` | For each item: `u8` number, width, height, 0, then its RGBA pixels. 503 as above |
| `/events` | Server-sent events, each only when it changes |

Events: `meta` (version, disc, language; the page reloads when it changes), `state` (at most one a second: life, rupees,
`first`, the 256 bits of the items had at least once, and `bits`, one for each flag) and `position` (at most four a
second: stage, room, coordinates and angle). A comment line every 15 seconds keeps the connection alive. Without a game
loaded they say `"game":false`.

`/data`:

- `world`: `[stage, room, region, x, z, moveX, moveZ, turn, area name, shape]`; `x`, `z` is where the room's zero is.
- `dungeons`: `[save table, name, door, [[stage, room, lowest floor, highest floor, moveX, moveZ, turn, shape]...]]`.
- `insides`: `[stage, room (-1: all), door, [rooms as above]]`.
- `stages`: `[name, gap, up, down]`; the numbers give the floor of a height, as in `dMapInfo_c::calcFloorNo`.
- `places`: `[kind, item, stage, room, x, y, z, floor]`, already moved. A place's flag has its same index in `bits`.
- `mapFlags`: where in `bits` the flags of the maps begin. `names`: the names of the items by number.

`stage` is an index into `stages`. A `door` is `[x, z, stage, room]` in the world, or null. A room's things are turned
and then moved to where the map draws it, as `dMapInfo_n::correctionOriginPos` does. A `shape` is
`[[x, z, x, z...], [[floor, [[flag, when, [[type, points...]...], [[width, points...]...]]...]]...]]`: strips of
triangles and lines, by index of point. `when` 0 and 1 are shown with the flag off and on; 2 always; 3 never.

## Working on the page

Copy `res/` out of a disc, then:

```sh
g++ -std=c++20 -O2 -I src/dusk/web_guide tools/web_guide/test_guide_data.cpp src/dusk/web_guide/guide_data.cpp -o test_guide_data
./test_guide_data <disc folder> /res/Msguk <output folder> [item pictures]
python tools/web_guide/serve.py <output folder>     # http://127.0.0.1:8089
```

The item pictures are lines of `item index`, from the `mTexture` column of `dItem_data::item_resource`. Never commit
the output: it is the game's.
