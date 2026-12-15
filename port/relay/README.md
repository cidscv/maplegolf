# Relay server

`mariogolf64-relay` carries online games' messages between players, so that
nobody has to forward a port on their router. The host's game makes a room
on the relay and shows its code, and the other players join the room by the
code. The relay passes the games' messages along without reading them, keeps
nothing on disk, and logs only rooms opening and closing, not addresses.

It's small: each player's game sends about 30 small messages a second, a
few kilobytes a second, so the cheapest virtual server is plenty for many
games at once. Lag between the players adds the trip to the relay and back,
so put it where the players are central to: for North America, in the
middle of the US, such as Chicago or Dallas.

## Get the program

Each release has the relay server's program for 64-bit x86 Linux,
`mariogolf64-relay-VERSION-linux-x86_64`, which needs nothing installed: it's
linked statically, C library and all. Beside it is its systemd service,
`mariogolf64-relay.service`. Download it from the release's page
and copy it to the server, or on the server, with the release's version,
as the [releases page](https://github.com/cidscv/maplegolf/releases) gives
it, for `VERSION`. The release's `SHA256SUMS.txt` checks the download, and
`curl -f` stops, rather than save GitHub's error page, if the version has
no release:

```sh
VERSION=v0.10.1
BASE=https://github.com/cidscv/maplegolf/releases/download/$VERSION
curl -fLO "$BASE/mariogolf64-relay-$VERSION-linux-x86_64" &&
    curl -fLO "$BASE/SHA256SUMS.txt" &&
    sha256sum -c --ignore-missing SHA256SUMS.txt &&
    sudo install -m 755 "mariogolf64-relay-$VERSION-linux-x86_64" /usr/local/bin/mariogolf64-relay
```

### Or build it

The relay builds from the repository with only a C compiler and CMake 3.20
or newer, and nothing of the game:

```sh
cmake -S port/relay -B build/relay -DCMAKE_BUILD_TYPE=Release
cmake --build build/relay
```

`-DMG64_RELAY_STATIC=ON` links it statically, as the release's is, which
is whole with musl's C library, as on Alpine Linux. The relay also builds
with the port, as `build/pc/PRESET/port/relay/mariogolf64-relay`.

## Run it

```sh
mariogolf64-relay [--port N] [--max-rooms N]
```

It listens on UDP port 27064 unless `--port` says otherwise, and takes up
to 256 rooms at once unless `--max-rooms` says otherwise. It runs until it's
interrupted or terminated, and tells the games in its rooms that it's going.

To run it as a service that starts with the server, put
[`mariogolf64-relay.service`](mariogolf64-relay.service), from the release
or here, on the server. It gives the relay a user of its own and nothing it
doesn't need:

```sh
sudo cp mariogolf64-relay.service /etc/systemd/system/
sudo systemctl daemon-reload
sudo systemctl enable --now mariogolf64-relay
journalctl -u mariogolf64-relay -f
```

Let UDP port 27064 in, in the server's firewall and in the hosting
company's, if it has one:

```sh
sudo ufw allow 27064/udp
```

## Point the game at it

The game uses the relay whose address it was built with, unless the relay
server field on the Multiplayer page, or `--relay HOST[:PORT]` on the
command line, names another. Builds use the project's relay,
`relay.norlandit.ca`, unless configured with another, or with none:

```sh
cmake --preset windows-mingw -DMG64_DEFAULT_RELAY=relay.example.com
cmake --preset windows-mingw -DMG64_DEFAULT_RELAY=
```

The Release workflow builds the Windows zip with the address in the
repository's `MG64_RELAY` variable, if set, under Settings, Secrets and
variables, Actions, Variables. With an address, players make and join
rooms by code straight away; without one, they type a relay's address
first, or the host forwards a port, and the others type the host's
address.

A build directory configured before keeps the address it was configured
with; give `-DMG64_DEFAULT_RELAY=...` once to change it.

## Update it

Download and install the new release's program over the old, as above,
with its `VERSION`, and restart the service:

```sh
sudo systemctl restart mariogolf64-relay
systemctl status mariogolf64-relay
```

The status should say `active (running)`. `status=203/EXEC` means that
the file installed isn't the program, as when a download saved an error
page: download it again, as above.

Rooms are held for a minute after their host's game goes, so that the
players come back to them; a room nobody hosts for a minute closes. Games
in progress, and held rooms, end when the relay restarts. A change to the relay's
messages changes `RELAY_PROTOCOL_VERSION`, and the relay then refuses games
of other versions, saying so: update the relay when you release a game
that needs it, as players update the game.
