# Tag Mode over the internet

Tag Mode finds other players on your own Wi-Fi by itself. To meet friends who live somewhere else, one of you runs a small server, and
everybody types in its address and a password. The server keeps each player's latest avatar card and hands everybody the others'. You
don't have to be in Tag Mode at the same moment: your card waits there.

It is meant for a group of friends. There is no public server, and khReVita never contacts one by itself: this is off until you set it up.

## For players

Ask whoever runs the server for the **address** and the **room password**. Then **Start + Select > Extras > Tag Mode online**:

1. **Server**: the address, a name like `example.org` or numbers like `203.0.113.7`. If the host gave you a port, add it: `example.org:27261`.
2. **Password**: the room password.
3. **Online**: On.

Now go to Tag Mode. The first friend's letter usually hangs on a balloon within half a minute, more come about one a minute. The same friend comes back when
their name or their avatar's look has changed, a day later at the earliest. If a letter got lost (you left without opening it, or didn't save),
the same avatar can come again after three days. Letters you still have are never doubled.

If the keyboard doesn't open, put the same things into `ux0:data/khrevita/settings.txt` while khReVita is closed:

    tag_online=1
    tag_server=example.org
    tag_password=the-room-password

If no letters come, look at the line under **Online** after some time in Tag Mode:

| It says | Which means |
|---|---|
| Connected. | All is well. Friends whose letters you have won't come again until they change something. |
| No network. | Wi-Fi is off, or flight mode is on. |
| The server's name was not found. | A typo in the address, or the host's name service is down. |
| The server did not answer. | The server is off, the port is not forwarded, or the port number is wrong. |
| The server did not take the password. | A typo: capital letters count. Many wrong tries in a row and the server ignores new players from your address for some minutes. |
| The server is full. | The host decides how many players there is room for. |
| The server's host has blocked you. | Ask them. |

**What is sent**: your avatar, its name and message, your title, how many chapters you finished, and the floor you chose. That's the card a DS sent. The other players see that and nothing else, not your internet
address and not your console's number. The **host** can see your internet address, as with any server, and can read every card.

**Taking your card back**: Extras > Tag Mode online > **Delete my card**. The server deletes it as you play on, and online is turned off.

## For hosts

You need a computer that stays on (a PC, a Raspberry Pi, a home server), Python 3.8 or newer, and a router you may change settings on.

### 1. Start it

Copy `server/khrevita_tag_server.py` into a folder of its own and start it:

    python3 khrevita_tag_server.py

On Windows, install Python from python.org and use `py khrevita_tag_server.py`. When the firewall asks, allow it, for public networks too. It does not ask when the server
is started without a window (over SSH, or as a service), and then nobody gets through. In that case, in PowerShell as administrator:

    New-NetFirewallRule -DisplayName "khReVita Tag Mode" -Direction Inbound -Action Allow -Protocol UDP -LocalPort 27260

A computer with two addresses in the same network (cable and Wi-Fi, say) may answer from the other one, and the game does not listen to that. Then add `--bind` and the
address the router forwards to, like `--bind 192.168.1.20`.

The first start makes `khrevita_tag_server.ini` beside it, with a **room password** made up for you. Open that file to see it. You can write your own there (8 to 63 characters), but
the made-up one is much harder to guess. The file also has the port, how many players there is room for (100), and after how many days without a visit a card goes (60). Start the server again
after a change. A new password means that everybody starts anew: the old cards are put aside.

Stop it with Ctrl+C. The cards are in `khrevita_tag_server.json`; copy that file if you want a backup.

Or in a container, from the repository's folder:

    podman build -t khrevita-tag server
    podman run -d --name khrevita-tag -p 27260:27260/udp -v khrevita-tag:/data khrevita-tag
    podman exec khrevita-tag cat /data/khrevita_tag_server.ini        # the password

Many container setups show every player under one address, the container's own. That's why the server runs with `--shared` there: it doesn't count by address what would
hurt everybody at once, and `new_an_hour` does nothing. Who has been on the server before always gets in. Only somebody new may have to wait
while a stranger is trying wrong passwords, and gets in once that stops. If you want to see your players' real addresses in the log, run the file without a container.

### 2. Forward the port

Your router has to pass **UDP port 27260** on to the computer the server runs on. Only you, the host, do this; players don't.

1. Give the computer a fixed address in your network (in the router: "address reservation" or "static DHCP").
2. Find "port forwarding" (or "virtual server", "NAT") and add: protocol **UDP**, outside port 27260, inside port 27260, that computer.
3. Allow UDP 27260 in the computer's own firewall.

Forward only this one port, and only UDP.

Some providers don't let you: if the address your router shows as its own (WAN) is not the one a "what is my IP" page shows, or starts with `100.64` to `100.127`, `10.` or `192.168.`, you share an address with other customers
(CGNAT) and forwarding can't work. Ask the provider for a public IPv4 address, or let another friend host. The game speaks IPv4 only.

### 3. Tell your friends

Give them your **public address** and the password. Home addresses change now and then; a free dynamic DNS name (many routers have it built in) saves telling
them again. The game looks the name up anew when the server stops answering.

In your own home, your public address may not work from inside, depending on the router. Then use the computer's local address (like `192.168.1.20`) on your own console.

### Looking after it

| | |
|---|---|
| `python3 khrevita_tag_server.py list` | who has a card: an ID, the last visit, the name and message |
| `... delete ID` | deletes a card. It comes back if the player does |
| `... block ID` | deletes it and keeps that player out |
| `... unblock ID` | lets them in again |

These work while the server runs (within some seconds). In a container: `podman exec khrevita-tag python3 /khrevita_tag_server.py --dir /data list`.

A block stops one copy of the game. Somebody who knows the password can come back as a new player, so to really get rid of someone, **change the password** and tell the others.

The log says when players come, go and meet, by ID and internet address. It has no names, messages or passwords in it.

### What to know before you open a port

- **Your friends learn your home's internet address.** That's how they reach you.
- **You see theirs**, in the log, and you can read every card. Don't publish either.
- **Keep it to people you know.** Names and messages are written by the players and shown to the others as they are. Don't post the password publicly.
- Without the password the server says almost nothing: it answers a knock with as many bytes as it got, and wrong passwords with silence. It can't be used to
  flood somebody else, and one address gets only so many tries.
- Whatever players send is checked by the server and again by every game before it's used.
- The password itself is never sent. Cards are encrypted on the way with a key made from it, so somebody who has the password *and* can listen in on the way could read them. This is home-made, from
  standard parts (SHA-256, HMAC, PBKDF2), and no expert has looked it over. Don't use a password you use anywhere else.
