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

Your name and a note of up to 26 letters go along with your avatar. Set them under **Start + Select > Extras > Avatar name** and **Avatar note**, before you open the Avatar Menu.

Now go to Tag Mode. The first friend's letter usually hangs on a balloon within half a minute, more come about one a minute. The same friend comes back when
their name or their avatar's look has changed, a day later at the earliest.
A new note comes too, at most one a day from each friend: open the balloon to read it, and it's in the letter you already have (nothing to scratch this time, and no second floor).
For that, the server and the game that gets the note need version 1.3.2 or later. With an older server a new note takes three days; an older game just keeps the old note. If a letter got lost (you left without opening it, or didn't save),
the same avatar can come again after three days. Letters you still have are never doubled. Two friends with the same name and exactly the same avatar share one letter, so give your avatar a look of its own.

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
| This is not the server you met here before. | Something else answers at this address, or the host set the server up anew. Ask the host. Only if they say it's new, choose **Trust the server anew** on the same page. If not, leave it: your game tells the other one nothing. |
| The console has no random numbers to give. | Restart the console. khReVita doesn't go online without them, because others could guess its keys. |

**What is sent**: your avatar, its name and message, your title, how many chapters you finished, and the floor you chose. That's the card a DS sent. The other players see that and nothing else, not your internet
address and not your console's number. The **host** can see your internet address, as with any server, and can read every card.

**Taking your card back**: Extras > Tag Mode online > **Delete my card**. The server deletes it as you play on, and online is turned off.

## For hosts

You need a computer that stays on (a PC, a Raspberry Pi, a home server) and a router you may change settings on. There's one file to start and one thing to set in the router. Everything
that keeps the server safe is on from the start.

### 1. Get Python

The server is a single file, and Python is the free program that runs it. You don't have to know anything about it. Take the current version, **3.15**. The oldest that works is 3.8, but versions before 3.11 no longer get security fixes, and this computer will be
reachable from the internet. Get it only from the places below: "Python download" ads and other sites aren't the real thing.

**Windows**

1. On [python.org/downloads](https://www.python.org/downloads/) get the **Python install manager**, or take the same thing from the Microsoft Store. Install it like any app.
2. Open **Terminal** from the Start menu, type `py install 3.15` and press Enter. If it asks something on the way, the suggested answer is fine. You don't need to be administrator.
3. Check: type `py --version`. It should answer `Python 3.15` and one more number.

**macOS**

1. On [python.org/downloads](https://www.python.org/downloads/) get the macOS installer, open it, and click through with everything as it is.
2. Check: open **Terminal** and type `python3 --version`.

**Linux**

You most likely have it. Check with `python3 --version` in a terminal. If it's missing, get `python3` from your system's own software store or package manager, not from a website.

**Keep it up to date.** That's part of hosting. On Windows, type `py install --update` now and then. On macOS, get the new installer from the same page. On Linux it comes with the system's updates. Restart the server afterwards.

### 2. Start it

1. Download `khrevita_tag_server.py` from the [releases page](https://github.com/Chimi6/khrevita/releases): it's under **Assets** of the newest release. Put it into a folder of its own, inside your user folder.
2. On Windows, open the port first: see "Windows' firewall" below. It's one line to paste, once.
3. Start it. On Windows, double-click the file. Anywhere else, open a terminal in that folder and type `python3 khrevita_tag_server.py`.
   If a double click does nothing or opens an editor, open the folder, right-click an empty spot, choose **Open in Terminal** and type `py khrevita_tag_server.py`.

The window tells you what you need: the **room password** it has made up, the address to use at home, and what to set in the router. Then it says who comes and goes. Leave it open.

    The Tag Mode server is running. Keep this window open.

      Room password        xxxx-xxxx-xxxx
      Address at home      192.168.1.20
      Address for friends  your public address (search the web for "what is my IP")

    To do once, so that friends can reach you: in your router's settings, look for
    "port forwarding" and forward UDP port 27260 to 192.168.1.20.

To stop it, type `stop`, press Ctrl+C or close the window. The cards are kept.

If something's wrong, it tells you what to do about it.

### Updating the server

1. Type `stop` in the server's window.
2. Download the new `khrevita_tag_server.py` from the [releases page](https://github.com/Chimi6/khrevita/releases) and put it over the old one, in the same folder. The name has to stay the same: if your browser
   saved it as `khrevita_tag_server (1).py`, rename it.
3. Start it again.

Replace only that one file. The password, the settings and everybody's cards are in the other files beside it, and they stay. Your friends don't have to change anything. The server doesn't
tell you when there's a new version, so have a look when a new khReVita comes out. The release notes say if the server changed.

### Windows' firewall

Do this once, before the first start. Right-click the Start button, choose **Terminal (Admin)** and paste:

    New-NetFirewallRule -DisplayName "khReVita Tag Mode" -Direction Inbound -Action Allow -Protocol UDP -LocalPort 27260

That opens this one port and nothing else.

Without it, Windows asks when the server starts. **Allow** works too, but it means more than it looks like: it lets *anything* you ever run with Python be reached, on every port. If Windows asks although you pasted the line, still click Allow, because Cancel
makes a rule that blocks Python and wins over yours. Then take Python off the list again: **Windows Security > Firewall & network protection > Allow an app through firewall > Change settings**, pick the Python entries, **Remove**.

When you stop hosting, close the port again (Terminal (Admin)), and take the forwarding out of your router:

    Remove-NetFirewallRule -DisplayName "khReVita Tag Mode"

Nobody has tried this part on a real Windows computer yet.

### 3. Forward the port

Your router has to pass **UDP port 27260** on to the computer the server runs on. Only you, the host, do this; players don't.

1. Give the computer a fixed address in your network (in the router: "address reservation" or "static DHCP").
2. Find "port forwarding" (or "virtual server", "NAT") and add: protocol **UDP**, outside port 27260, inside port 27260, that computer.
3. Allow UDP 27260 in the computer's own firewall, if it has one. For Windows, see below.

Forward only this one port, and only UDP.

Some providers don't let you: if the address your router shows as its own (WAN) is not the one a "what is my IP" page shows, or starts with `100.64` to `100.127`, `10.` or `192.168.`, you share an address with other customers
(CGNAT) and forwarding can't work. Ask the provider for a public IPv4 address, or let another friend host. The game speaks IPv4 only.

### 4. Tell your friends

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

Players choose their own names, and somebody can call themselves almost like a friend of yours, with letters that only look the same. `list` marks names with unusual letters with a `*` and shows a `?` for what you couldn't see. If a name in an order could mean
more than one player, nothing happens yet: you get everybody it could be, with their messages, and type the ID instead.

A block stops one copy of the game. Somebody who knows the password can come back as a new player, so to really get rid of someone, **change the password** and tell the others. Somebody with the password can also slow down the others' logins if they really try, so give it only to people you trust.

**Your own settings.** You don't need any. If you want to change the password, the port, how many players there's room for (100) or after how many days without a visit a card goes (60), they're in
`khrevita_tag_server.ini`, next to the server. Start the server again after a change. A new password means that everybody starts anew. The old cards are put aside, and if you go back to an earlier password, its cards come back. The made-up password is much harder to guess than most that people think of.

The cards are in `khrevita_tag_server.json`, and `khrevita_tag_server.key` is how your friends' games recognise your server. Copy both if you want a backup or move to another computer. Without the key file the server makes a new one, and every friend's game says that
this is not the server they met before, until they choose **Trust the server anew**. Don't show the key to anybody: whoever has it, and the password, can pretend to be your server. With that and what they listened in on earlier, they can also learn who came. With the card file as well, they can log in as any of your players, which throws that player out for the moment. They
can't read, change or delete cards that way. If you think somebody got at these files, change the password and delete the key file, and tell your friends that the server is new.

**If friends can't reach you**, go through these:

- The forwarding has to be for **UDP**, and to the address the window shows. Type `info` to see it again.
- If Windows asked about the firewall and you clicked Cancel, or your account isn't an administrator's, it now blocks Python without saying so, even if you opened the port. In "Windows Defender Firewall with Advanced Security", under Inbound Rules, delete the
  red rules for Python, or have an administrator do it.
- After half an hour the window tells you if nobody from outside your home has got through yet, and it tells you when the first one does.

### What to know before you open a port

- **Your friends learn your home's internet address.** That's how they reach you.
- **You see theirs**, in the log or when one is blocked, and you can read every card. Don't publish either.
- **Keep it to people you know.** Names and messages are written by the players and shown to the others as they are. Don't post the password publicly.
- Whatever players send is checked by the server and again by every game before it's used.
- The password itself is never sent, and cards are encrypted on the way. Somebody who listens in can't read them, not even with the password, and can't take over another player.
- Each game remembers your server from the first time it connects. If something else ever answers at your address, the game says so and tells it nothing. **The first time is the weak spot**: a fake server that's already there then gets remembered instead, if it knows the password.
- How it all fits together is home-made, from standard parts (SHA-256, HMAC, PBKDF2, X25519), and no expert has looked it over. Don't use a password you use anywhere else.

### How it protects itself

You don't have to set any of this up. It's on from the start.

- **Guessing the password.** 20 wrong ones from one address within ten minutes, or 100 within a day, and that address is blocked for an hour. Next time it's four hours, then sixteen, then a day. Someone who types it wrong a few times is fine.
- **A block doesn't hit your friends.** If a friend has been on your server before and has the right password, they get in even from a blocked address, a second or two later than usual, and even while somebody in the same house or school (which often share one address) goes on guessing. Only somebody new has to wait, or you lift the block with `unblock`.
- **Players who overdo it.** A game that floods the server or keeps sending broken cards is held off for ten minutes, longer if it happens again. A bad connection or coming and going a lot won't do that. Whether somebody stays out for good is up to you: `block`.
- **Strangers get nothing.** Without the password there's no list, no name and no card to see. The server can't be used to flood somebody else either: it never sends more than it got.
- **It stays small.** Memory and the server's own files have limits. In a window nothing else is kept. If you send its log to a file yourself, that file grows, by several megabytes a day at worst, and clearing it out is up to you.

And what it can't do:

- A big enough flood fills your internet line, or keeps the server so busy that a friend needs a few tries or doesn't get in at all. No program at home can stop that. Everything works again once it's over.
- The password is the lock. The made-up one would take longer than anybody has. A short or common one can be guessed, and then the server tells you so when it starts, though it doesn't notice every bad one.
- **A weak password can be guessed without asking your server.** If somebody listens in while a friend connects, or sets up a fake server that a friend's game tries for the first time (a typo in the address, or your old internet address that now belongs to someone else), they
  get something to test passwords on at home, as fast as they like. The made-up password holds against that. A word, or a word and some digits, doesn't.
- Someone with the password can come back under a new ID. Then change the password.
- No security expert has reviewed any of this.

The files are readable by your account only. On Windows that's true if the server's folder is inside your own user folder, like `C:\Users\you`. `khrevita_tag_server.blocks.json` has the blocked internet addresses in it; don't publish it. And don't start
the server as root or administrator: it doesn't need that, and it tells you if you do.

## For those who want more

None of this is needed.

### Without a window

If nobody's looking at it (as a service, or with its output in a file), the server writes a log instead: when players come, go and meet, by ID and internet address, with no names, messages or passwords in it. The orders work from another terminal in the
same folder, within some seconds: `python3 khrevita_tag_server.py list`, `... block Kairi` and so on. `... password` makes up a password.

On Windows, the firewall doesn't ask when the server is started without a window (over SSH, or as a service), and then nobody gets through unless you opened the port as described above.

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
hurt everybody at once, and never blocks that address. `new_an_hour`, the number of new players an hour, counts for all together: twice that many can come at once. Who has been on the server before isn't held up by that. Somebody new may have to wait
while a stranger is trying wrong passwords, or when one of you uses up the places for new players. If you want to see your players' real addresses in the log, run the file without a container.

In a container, the orders are like this: `podman exec khrevita-tag python3 /khrevita_tag_server.py --dir /data list`.
