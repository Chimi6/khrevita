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
| The server did not take the password. | A typo: capital letters count. After 20 wrong tries the server ignores new players from your address for an hour or more; your host can lift that. |
| The server is full. | The host decides how many players there is room for. It also says this for a while to a game that asks far too often. |
| The server's host has blocked you. | Ask them. |

**What is sent**: your avatar, its name and message, your title, how many chapters you finished, and the floor you chose. That's the card a DS sent. The other players see that and nothing else, not your internet
address and not your console's number. The **host** can see your internet address, as with any server, and can read every card.

**Taking your card back**: Extras > Tag Mode online > **Delete my card**. The server deletes it as you play on, and online is turned off.

## For hosts

You need a computer that stays on (a PC, a Raspberry Pi, a home server) and a router you may change settings on. There's one file to start and one thing to set in the router. Everything
that keeps the server safe is on from the start.

### 1. Start it

1. Get [Python](https://www.python.org/downloads/) 3.8 or newer, if the computer doesn't have it.
2. Put `server/khrevita_tag_server.py` into a folder of its own, inside your user folder.
3. Start it. On Windows, double-click the file. Anywhere else, open a terminal in that folder and type `python3 khrevita_tag_server.py`.
4. If Windows' firewall asks, click **Allow**, for public networks too.

The window tells you what you need: the **room password** it has made up, the address to use at home, and what to set in the router. Then it says who comes and goes. Leave it open.

    The Tag Mode server is running. Keep this window open.

      Room password        xxxx-xxxx-xxxx
      Address at home      192.168.1.20
      Address for friends  your public address (search the web for "what is my IP")

    To do once, so that friends can reach you: in your router's settings, look for
    "port forwarding" and forward UDP port 27260 to 192.168.1.20.

To stop it, type `stop`, press Ctrl+C or close the window. The cards are kept.

If something's wrong, it tells you what to do about it.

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

Type these into the server's window and press Enter:

| | |
|---|---|
| `list` | who has a card, when they were last here, and their message |
| `block Kairi` | deletes that player's card and keeps them out |
| `unblock Kairi` | lets them in again |
| `blocks` | who is kept out at the moment, and until when |
| `unblock 203.0.113.7` | lifts the block of an internet address |
| `delete Kairi` | deletes a card. It comes back if the player does |
| `info` | the password and the addresses again |
| `stop` | ends the server |

If two players have the same name, use the ID that `list` shows.

A block stops one copy of the game. Somebody who knows the password can come back as a new player, so to really get rid of someone, **change the password** and tell the others.

**Your own settings.** You don't need any. If you want to change the password, the port, how many players there's room for (100) or after how many days without a visit a card goes (60), they're in
`khrevita_tag_server.ini`, next to the server. Start the server again after a change. A new password means that everybody starts anew: the old cards are put aside. The made-up password is much harder to guess than most that people think of.

The cards are in `khrevita_tag_server.json`; copy that file if you want a backup.

**If friends can't reach you**, go through these:

- The forwarding has to be for **UDP**, and to the address the window shows. Type `info` to see it again.
- Windows asks about the firewall only once. If you clicked it away, or your account isn't an administrator's, Windows now blocks Python without saying so. In "Windows Defender Firewall with Advanced Security", under Inbound Rules, delete the
  red rules for Python and start the server again, or let an administrator do that and click Allow.
- After half an hour the window tells you if nobody from outside your home has got through yet, and it tells you when the first one does.

### What to know before you open a port

- **Your friends learn your home's internet address.** That's how they reach you.
- **You see theirs**, in the log or when one is blocked, and you can read every card. Don't publish either.
- **Keep it to people you know.** Names and messages are written by the players and shown to the others as they are. Don't post the password publicly.
- Whatever players send is checked by the server and again by every game before it's used.
- The password itself is never sent. Cards are encrypted on the way with a key made from it, so somebody who has the password *and* can listen in on the way could read them. This is home-made, from
  standard parts (SHA-256, HMAC, PBKDF2), and no expert has looked it over. Don't use a password you use anywhere else.

### How it protects itself

You don't have to set any of this up. It's on from the start.

- **Guessing the password.** 20 wrong ones from one address within ten minutes, and that address is blocked for an hour. Next time it's four hours, then sixteen, then a day. Someone who types it wrong a few times is fine.
- **Your friends still get in.** If a friend has been on your server before and has the right password, they get in even from a blocked address. That matters when a whole house or school shares one. Only somebody new has to wait, or you lift the block with `unblock`.
- **Players who overdo it.** A game that floods the server or keeps sending broken cards is held off for ten minutes, longer if it happens again. A bad connection or coming and going a lot won't do that. Whether somebody stays out for good is up to you: `block`.
- **Strangers get nothing.** Without the password there's no list, no name and no card to see. The server can't be used to flood somebody else either: it never sends more than it got.
- **It stays small.** Memory, files and the log have limits, so nobody can fill your disk.

And what it can't do:

- A big enough flood fills your internet line, and no program at home can stop that. Everything works again once it's over.
- The password is the lock. The made-up one would take longer than anybody has. A short or common one can be guessed, and then the server tells you so when it starts, though it doesn't notice every bad one.
- If you change the password to a common word and somebody listens in on the way, they can find it at home, without asking your server at all.
- Someone with the password can come back under a new ID. Then change the password.
- No security expert has reviewed any of this.

The files are readable by your account only. On Windows that's true if the server's folder is inside your own user folder, like `C:\Users\you`. `khrevita_tag_server.blocks.json` has the blocked internet addresses in it; don't publish it. And don't start
the server as root or administrator: it doesn't need that, and it tells you if you do.

## For those who want more

None of this is needed.

### Without a window

If nobody's looking at it (as a service, or with its output in a file), the server writes a log instead: when players come, go and meet, by ID and internet address, with no names, messages or passwords in it. The orders work from another terminal in the
same folder, within some seconds: `python3 khrevita_tag_server.py list`, `... block Kairi` and so on. `... password` makes up a password.

On Windows, the firewall doesn't ask when the server is started without a window (over SSH, or as a service), and then nobody gets through. In that case, in PowerShell as administrator:

    New-NetFirewallRule -DisplayName "khReVita Tag Mode" -Direction Inbound -Action Allow -Protocol UDP -LocalPort 27260

A computer with two addresses in the same network (cable and Wi-Fi, say) may answer from the other one, and the game does not listen to that. Then add `--bind` and the
address the router forwards to, like `--bind 192.168.1.20`.

### Starting it with the computer (Linux)

If you'd like it to run without a window, put the server into `~/khrevita-tag` and this into `~/.config/systemd/user/khrevita-tag.service`:

    [Unit]
    Description=khReVita Tag Mode server

    [Service]
    ExecStart=/usr/bin/python3 %h/khrevita-tag/khrevita_tag_server.py
    Restart=on-failure
    RestartSec=10
    NoNewPrivileges=yes
    MemoryMax=300M
    TasksMax=10

    [Install]
    WantedBy=default.target

Then `systemctl --user enable --now khrevita-tag`, and `loginctl enable-linger` so that it runs while you're logged out. The log: `journalctl --user -u khrevita-tag`.

### In a container

From the repository's folder:

    podman build -t khrevita-tag server
    podman run -d --name khrevita-tag --read-only --cap-drop all --security-opt no-new-privileges --memory 256m --pids-limit 20 --cpus 1 --log-opt max-size=5m -p 27260:27260/udp -v khrevita-tag:/data khrevita-tag
    podman exec khrevita-tag cat /data/khrevita_tag_server.ini        # the password

With Docker it's the same, with `docker` for `podman`. The long line takes away everything the server doesn't need: it isn't root in there, can't write anywhere but in `/data`, and has limits for memory, processes and processor.

Many container setups show every player under one address, the container's own. That's why the server runs with `--shared` there: it doesn't count by address what would
hurt everybody at once, never blocks that address, and `new_an_hour` does nothing. Who has been on the server before always gets in. Only somebody new may have to wait
while a stranger is trying wrong passwords, and gets in once that stops. If you want to see your players' real addresses in the log, run the file without a container.

In a container, the orders are like this: `podman exec khrevita-tag python3 /khrevita_tag_server.py --dir /data list`.
