# The Avatar Sector

The 100-floor system sector of the title's AVATAR MENU: how the game makes it (decomp us-abi2 6ef5a07b5), what of it needs
wireless, and what the port does. Names are the decomp's; `P+0x...` is an offset into a slot's save data
(`g_saveBits_0205fe0c`). Facts from outside the code are marked (wiki): KH Wiki, "Avatar Menu"
(https://www.khwiki.com/Avatar_Menu) and "System Sector" (https://www.khwiki.com/System_Sector).

## Unlocking and entry

- The title shows AVATAR MENU as soon as one save slot is used (`ApplyPanelMenuFlags_02061bf4`: entry 2; only entry 3, the
  theater, waits for bit 0xbea, the finished story). It opens the Load screen, then scene 3 (`StartSceneAfterTitle_02061b30`),
  ov002, on that slot's data.
- ov002's menu loads a page's overlay: Customize Avatar ov014, **Avatar Sector ov013**, Tag Mode ov015; Save writes the slot
  (`UpdateSaveMenuState`). Avatar Sector is grey until the slot holds one floor (`InitMenuContext_0206331c`).
- No story flag is involved. The earlier guess (world 0x15's 13-floor sector and session bit 0x380c as the unlock) is wrong:
  those belong to a story sector (`CommitResultsRewards_020bd0a0`), nothing in ov002, ov013 or ov015 reads them.

## Floors

A floor is a **balloon letter** from another player's avatar, got in Tag Mode: a 0x4c-byte record (`AppendProfileHistory_02066ff8`),
up to 90 in order from P+0xcb4 (`func_ov002_02066fe0`); a 91st pushes the oldest out.

| Record | |
|---|---|
| +0x00, +0x0f | name (10) and message (26 characters), 12 bits each: a page number and a low byte (`PackWideChars12_02065ff4`) |
| +0x36 | the day met: year from 2000 (7 bits), month (4), day (5) |
| +0x38 bits 0-3, 4-8 | the sender's title and trophies |
| bits 9-13 | **floor challenge**, 0-31: a row of `data_ov034_020be9d8` (its number, then the rule) |
| bits 14-16 | **floor code**, 0-5: Breezy, Twisty, Tricky, Sparkly, Feisty, Bumpy (the "variant") |
| bits 17, 19 | looked at in the list, cleared (18: reset when the floor is cleared, not followed further) |
| +0x3c | 16 bytes: the avatar's parts, 22 packed fields (`GetPackedField_02069690`) |

After every nine letters' floors the list has a floor of its own: letters + (letters + (letters + 1) / 10 + 1) / 10
(`InitPanelScene_0206c480`), so 90 letters make 100 floors, 10 of them "SP challenge" floors.

State after the records (P+0x277c): number of letters (7 bits), the player's title 0-10, the virus counter and flag, the last
visit's date and happiness, two masks for the ten SP floors (seen, cleared). The highest floor cleared is global bits 0x9f0-0x9f6;
the next one is open (`RecordPanelClear_02070f50`: also the title, floor / 10).

**From the list to a floor** (the code earlier branches looked for): `LeavePanelScene_0206f978` (ov013) fills the scene handoff
`data_0206085c` (+4 a checksum of the avatar's name and parts, +6 the exit mode, floor code, challenge and a virus bit, +8 the
floor's number, +9 the number of floors, +0xa the highest cleared) and starts the field scene with stage 900, kind 3.
`InitResultsScene` (ov034) then takes stage-table group 0x1a:

- a letter's floor: the seed is **the checksum**, so one avatar always gives the same rooms; the rules come from entry
  `0x14 + code`, the challenge from the record, the enemies' level is the floor's number (`SetupStageParams_020bdf10`);
- a tenth floor: a random seed, entry `floor / 10 * 2 - 1`: one room, with its own challenge and wager. The table's levels are
  10, 20, ... 90 and 99.

ov024 lays out the board (`BuildBoardLayout_020b5828`). The way back goes through `ExitSessionAndCommitSave_02062838` (scene 3 with
the handoff): exit mode 3 is Next Floor, 4 cleared and out, 1 the rewards looked at, 2 left (`ResolvePanelExitMode_020717c0`).

| Floor | Bug enemies seen in the port | Challenge |
|---|---|---|
| 10 | 30 Soldiers | no recovery commands (x1.5) |
| 20, 50 | a Core Blox | damage at most 24 times (x2.0); at most 19 misses (x2.0) |
| 30, 40, 60 | 3 Bandits, an Invisible, 3 Blox Bugs (wiki) | under 60 s on the ground; out in 30 s; a Finish command |
| 70, 80 | 99 Shadows, Wyverns (wiki) | out in 150 s; 58-70 Heartless |
| 90 | three Core Bloxes | 50 blox (x3.5) |
| 100 | Data-Riku | a Finish command in under 60 s (x5.0) |

## Rewards

- A letter floor's challenge met gives an avatar part, of the floor's avatar first (`InitRecordResultScreen_0206df40`). The floor
  counts as cleared, and the next opens, whether or not the challenge was met.
- SP: floors pay SP, tenth floors take a wager of 10, 30 or 50 %. Exit System Sector opens the shop
  (`SetupResultsShopList_020be328`, some rows once only: a mask per stage group in the save); rows show as "???" until the floor they
  need (`IsResultsShopEntryUnlocked_020bdb70`), up to D-Blizzaga (1,000,000 SP) for floor 100. Its last two rows redeem SP for EXP
  (10 %) or munny (1 %).
- Titles every ten floors, "Legend" at 100. Tag Mode offers more floor codes and challenges as floors are cleared (wiki).

## Tag Mode: what needs wireless

ov015 looks for other DS systems by turns as a parent and by scanning. An avatar arrives from (`PrepareOpponentProfile_020735bc`):

1. another Re:coded player: that needs a second game;
2. any other DS signal (PictoChat, a Wii): one of 50 fixed avatars;
3. **nobody**: about twice a second `TickConnectState_02072a9c` rolls one in 5000 and makes one up, a fixed one (25 %) or one of 50
   names with random parts, floor code and challenge (`GenerateRandomProfile_02072dd8`). Some 40 minutes a letter. (wiki: "an
   hour or two".)

So the whole sector can be had on one offline DS, slowly. Each letter opened gives its floor and a scratch card (stylus only;
its items, puppies and parts work without wireless). It also raises the chance of a virus on the next floor played (a counter
out of 200, `UpdatePlayerCounter_0206f5d8`).

**In the port** the wireless manager is `port/runtime/khr_wm.c`. Other copies of the port on the local network are found (case 1, "Over Wi-Fi"
below); else every request succeeds and nobody is near, so case 3 works as on a DS alone. Case 2 never happens. Two settings (`docs/port/layouts.md` "Settings"), neither changing anything unless set:
- `tag_letters=<seconds>`: a letter that often on average, 50 at least. The recommended stand-in for street passing: at 60, a
  full sector takes about an hour and a half in Tag Mode instead of 60 hours. In the settings menu since 2026-12-24: Extras > Avatar letters, Original (0), Faster (300, the default outside headless runs) and Fast (60);
- `player_name=`, `player_message=`: the DS owner's nickname and message, which the avatar carries (default "Sora"; none in
  headless runs). The game censors words in them, also inside others ("Hello").

### On air

Tag Mode uses the SDK's WH helpers over WM, a parent and up to three children, wireless game id (ggid) 0x401259. Its states are the table
at `data_ov015_0207e804` (enter, update, leave), stepped 30 times a second by `TickConnectState_02072a9c`:

| State | |
|---|---|
| 0, 1, 2 | made, nothing, ending: the wireless is taken down (reset, `WM_End`) |
| 3 | idle: up again, then a coin (`HandleMatchTransition_02073034`): 4 or 5 |
| 4 | parent to be: how busy are channels 1, 7, 13; the quietest is taken (`UpdateWirelessParentState_020730ac`), then 6 |
| 5 | child to be: starts scanning (`HandleConnectTransition_02073150`), then 7 |
| 6, 7 | 200 steps (6.7 s) as a parent, or scanning and, from the first parent of that ggid found, as its child; then all is reset, back to 3 |

- **Beacon.** Nothing of the player's is in it: the ggid, a counter as group id, no user game info, "entry open". The scanning side sorts what it
  hears: not a DS game (one in 750 becomes case 2), another ggid (case 2), our ggid: joined.
- **Data.** Once linked, both sides send at every step, on MP port 14, the same 0x80 bytes: the player's card, 0x70 bytes made once as Tag Mode
  starts (`InitPlayerCard_0206f524`), then zeros. No order, no reply, no "received": the repetition is the retry. The parent's packet goes to every child;
  children do not hear each other.
- **Done** is when the first packet is there (`ReceiveChildCardData_02073284`, `ReceivePeerCardData_02073348`): later ones are passed over until it has
  been dealt with (`PrepareOpponentProfile_020735bc`). The link stays up until the 200 steps are over, and nothing tells one side whether the other got
  its card; if not, a later meeting makes up for it.
- **Checks** (`IsPlayerCardValid_020736e0`): lengths of the texts, each part below its number of parts, small limits for the bytes. Then
  `AddReceivedPlayerCard_020721ec` refuses a card whose MAC address was among the last 30 met since Tag Mode began, one that equals a letter in
  the save by name and parts, and a fourth while three hang on the balloons.

| Card | |
|---|---|
| +0x00 | the avatar's parts, 16 bytes |
| +0x10, +0x26 | nickname (10 characters) and message (26), UTF-16, ended by 0 |
| +0x5c | the day met: filled in by the receiver |
| +0x5e | the sender's MAC address |
| +0x64, 65 | a virus aboard; title |
| +0x67, 68 | floor challenge, floor code |
| +0x6b, 6c | chapters finished; a made-up avatar (0 on air) |

### Over Wi-Fi

With the setting `tag_wifi` (on; off in headless runs; Extras > Tag Mode Wi-Fi) two copies on the same network meet in the game's own Tag Mode, screens and rules: the
wireless manager answers the game's WM requests with what happens on the network. That level (not WH, not the exchange above it) was taken because the game asks
little of it, a dozen requests and one kind of data, and everything above, the turns, the timing, the checks, the balloons, stays the game's
code without a patch. In the port only `khr_wm.c` knows of WM; `port/runtime/khr_air.c` does the talking (no game in it, so it is tested alone), `port/host/net.h` is the
network (`host/linux/net.c`, `host/vita/net.c`).

| The game asks | The port |
|---|---|
| start as a parent | makes up a session number, answers ASK with HERE while it has room |
| scan | ASK to everybody five times a second; a scan's answer describes one of the parents heard in the last half second |
| connect | JOIN ten times a second until YES (a child's number, 1 to 3), 1.5 s at most, then "failed" |
| send on port 14 | DATA to each it is linked with, 15 a second at most; the answer is "sent" at once |
| end, reset | BYE twice to each |

UDP port 27259. A packet has 28 bytes, DATA 128 more: `KhTM`, version 1, kind, size, sender, receiver, session, value (`khr_air.c`). A link silent for three
seconds is over; ALIVE goes out twice a second if nothing else does. A step takes at most 64 packets.

**Safety and privacy.** Broadcasts go to the local networks' own broadcast addresses, all packets with a time to live of 1, so no router passes them on; what
does not come from an address of the local network is dropped; VPN links are left out. There is no server here (that is another way, below). The sockets are open from the wireless's start in
Tag Mode to its end. Sent is what a DS sends, the card, only to a copy that asked to join or was joined. Its MAC address is made up at each start of the program, and stands in
the shared work area only while Tag Mode is loaded. Whatever comes in must have its kind's exact size, and for a link its address, station
and session; the card's texts must end where they have to and hold characters only, its bytes be in their limits, the unused ones are cleared
(`khr_air_card`): the game's own check looks for a text's end without a limit. It is not encrypted: who is on the same network can read a card,
as anybody near could on the DS. A public Wi-Fi often keeps its machines from each other; then nobody is found. On a PC the firewall must let UDP 27259 in.

**The random numbers** are stirred once as the network opens: two copies started alike would toss the same coins, be parents at the same time and never meet (seen in the first try).

**Checked** (2026-12-24, Linux; `air_test` also with ASan and UBSan):
- `air_test`: packets and cards good and bad, 2 to 6 machines on a made-up network with 0 to 60 % lost, one that goes without a word, 2,000,000 hostile packets.
  Two machines have each other's card after 10 s on average, 47 s at most in 40 tries (20 % lost: the same).
- `tools/tagtest.py`: two copies of the game at once on one PC, two saves, names, messages and avatars, on the real clock: each one's save
  has the other's letter; the same with 20 % lost; one killed, or stopped dead, as soon as they are linked: the other goes on and saves; one alone.

Not checked: two machines, the Vita (`docs/port/vita.md` "To try: Tag Mode over Wi-Fi"), a third copy in the game itself (the made-up network has six).

### A new note

The DS refuses a card whose avatar (parts and name) has a letter in the save, whatever its note says. In the port a card with another note is taken once more (`port/runtime/khr_note.c`, four
patches in `port/patches/ov015`):

- `AddReceivedPlayerCard_020721ec`: the balloon hangs as any other. On the local network only if the letter's "Last Met" is not today, which makes it one note a day; a server counts its 20 hours itself.
- `OpenResultPanel_02071ab4`, `func_ov015_02071bec`: opening it puts the note and the day into **the letter that is there** and shows it: "You met ...! There is a new note for you." There is no scratch card, no
  floor, and nothing is counted (letters, happiness, virus), so there is nothing to farm. In the one-screen layout this is page `tag:3`.
- `UpdatePanelShareState_02071100`: leaving with the balloon unopened keeps the note as it keeps any letter.

The rest of the record stays: place, floor code and challenge, looked at, cleared, title and trophies. The letter is looked for again when the balloon is opened: if it is gone by then (a 91st letter pushed it out),
the card becomes an ordinary letter. Of several letters alike the last one is meant. Notes are compared as the save keeps them (12 bits a character). An empty note is none: the letter keeps the one it has. Avatars that
the game makes up are left out, so without a network nothing changes. The record does not say whose it is: two friends with the same name and parts are one letter, and the note is that of whoever was met last.

The server keeps with each meeting the note that was handed over (a third entry in the file's `met`; older files are read, and the note the player has then counts as the one the others had; older servers read the new file).
Only the same player's new note is passed on under this rule, not that of another who looks alike. The packets are as before. A 1.3 or 1.3.1 game refuses the card and says it had it, as it always did: the server is done with that note
after one minute's turn. With a 1.3 server the note comes by the rule of three days.

### Over the internet

With the setting `tag_online` (off; Extras > Tag Mode online) Tag Mode also takes cards from a server that one of the players runs: `server/khrevita_tag_server.py`
(how to run and use it: `docs/tag_server.md`). It is a mailbox: it keeps each player's latest card and hands it to the others, whether or not both are there at the time. A live link
between two players was left out as a mechanism of its own because the mailbox gives the same: a player who is there asks every five seconds, and cards of those present come first, so two
who are in Tag Mode together have each other's card within seconds, in both directions. Beside `tag_wifi` nothing changes: another socket, another port.

| File | |
|---|---|
| `port/runtime/khr_post.c/.h` | the player's side of the protocol; no game in it, never waits |
| `port/runtime/khr_sha256.c/.h` | SHA-256, HMAC, PBKDF2 |
| `port/third_party/monocypher.c/.h` | X25519 (Monocypher 4.0.2, unchanged; `THIRD_PARTY.md`) |
| `port/runtime/khr_online.c/.h` | settings, log, the servers' keys, the card's removal |
| `port/runtime/khr_wm.c` ("somebody whose card a server handed over") | makes a meeting of a card |
| `port/host/net.h` (`khr_net_open_far`, `khr_net_lookup`) | a socket for one server; names looked up by a thread of its own |

**The meeting.** A card that waits is a parent the game's scan finds (when no local one is there), under the station number the server gave. The game joins it, is told of the link at the next VBlank, and of the card as of any received on
port 14, and does the rest as ever: its checks, the balloon, the letter with its floor and scratch card. The game's list of the last 30 it met says when it had the card; only then the server hears so, and until then it offers the same one. While three letters hang,
or one is being opened, nobody is found and the card waits. A friend in the same room is met on Wi-Fi and through the server under two station numbers: `khr_wm.c` compares name and parts, so one balloon hangs, not two.

**The rules** (server, `choose`). One card a minute for a player; the game's side takes none within 45 s, whatever the server says. Those present first, then those never met, then the latest visitor. A card is "the same" by what the game itself goes by, the avatar's
parts and name: the same one comes again after three days at the earliest (a letter may have been lost unopened or unsaved; the game passes over one it still has), one that looks otherwise, or has another note, after 20 hours ("A new note" below). A card that looks like the player's own is never handed out.

**Who is who.** `tag_key` in `settings.txt`, 16 random bytes made at the first use, stands for the player. It never leaves the console. An HMAC of it with a server's lasting key is the player's lasting secret for that server; the server learns the public key to it, which proves nothing by itself and differs from server to server, so two servers cannot tell that it
is the same player and none can pass for the player anywhere. For the others the server makes a station number of the public key with a secret of its own. The server's lasting key is in `khrevita_tag_server.key` (0600) and outlives a new password; a damaged file stops the start and is never replaced
by itself. The game keeps it for each address and port from the first login that succeeded (`tag_known1` to `tag_known8`, the latest first). The console's MAC address is nowhere: on the local network the station is random for each run of the program (`khr_wm_overlay`), and the server gets none at all. Players never see each other's internet addresses; the host sees them.

**The packets.** UDP, port 27260. The player asks, the server answers, never by itself; the same bytes are sent again until the answer is there (after 1, 1, 2, 2, 3 s; 12 s in all, then again after 10 s, 20 s, ... 5 min, with the name looked up anew). Little end first; each
begins with `KhTS`, version 2, kind, size (2), and has its kind's exact size.

| Kind | Bytes | Behind the head |
|---|---|---|
| 1 HELLO | 96 | nonce (16), zeros |
| 2 CHALLENGE | 96 | the nonce, the server's time (4), 0 (4), cookie (16), the room's salt (16), the server's lasting public key S (32) |
| 3 LOGIN | 144 | nonce, time, 0, cookie, the player's passing public key e (32), the player's lasting public key encrypted (32), MAC (16), gate (16) |
| 4 WELCOME | 88 | the session (8), 0 (8), the server's passing public key f (32), status encrypted (16), MAC (16) |
| 5 POST | 184 | sealed: the tag of the card had last (8), whether one is wanted (1), 0 (7), the player's card (128) |
| 6 MAIL | 184 | sealed: status, whether there is a card, how many others are here, seconds to wait, 0 (4), its tag (8), the card (128) |
| 7 FORGET, 8 DONE | 56 | sealed: nothing; the card is deleted |
| 9 BYE | 56 | sealed: the tag; no answer |

Sealed: the session (the cookie's first 8 bytes), a counter (4), 0 (4), the encrypted contents, a MAC (16) over all before it. Keys: the room's is PBKDF2-HMAC-SHA256 of the password (`khTS room` and the salt, 20,000 rounds; the game does 64 a VBlank, five seconds,
once a run); the session's comes out of the login below; from that come a MAC and an encryption key for each direction. Encryption is HMAC in counter mode, MACs are cut to 16 bytes.

**A login.** The order of Noise's IK pattern, as in WireGuard, with the room's key at the start; HMAC is `H(key, ...)`, `e·S` is X25519 of the one's secret and the other's public key, P the player's lasting key:

    gate     H(H(room, "gate"), LOGIN before it), 16 bytes: the password is known
    first    H(room, "first", SHA-256(LOGIN up to and with e, salt, S), e·S)      encrypts P
    second   H(first, "second", P encrypted, P·S)                                 its MAC over LOGIN before it: the sender has P's secret
    session  H(second, "session", SHA-256(LOGIN without the gate), f, e·f, P·f)   WELCOME's MAC: the server has S's secret and the password

A result that is all zeros ends it on either side. The server looks at the cookie first, then at the limit for one cookie, then at the gate (two hashes), and only for a right password at the limits for costly logins (20 at once and 4 a second for an address, 60 and 20 for one that players came from, 100 and 40 for
all the others together and for each address with `--shared`); then it computes: four times X25519 and one new key, 1.3 ms each in Python (`x25519`, RFC 7748's ladder, started from random multiples so that its time does not tell the secret). The game does one X25519 a VBlank. How long each takes on the console stands in the log at each login (`the login's 6 X25519 steps took ... ms, the longest ... ms`): to be looked at, not yet measured. It looks at S before anything else: another one than it
knows is told nothing, and the player reads so ("Trust the server anew" forgets the known one). A password-based key exchange (CPace and the like) would also keep a recorded login from being tried against a word list, but makes the server compute before the sender has proved anything.

**Safety.**
- *Without the password* a sender gets one thing: 96 bytes for 96. HELLO leaves nothing behind (the cookie is an HMAC of the address, nonce and time, good for 20 s, once). A wrong password is answered with silence, so nothing made with it is ever handed to somebody who only asks.
  CHALLENGE is therefore the one packet that is not authenticated; its bytes go into the login's first key, so with any of them changed the login fails.
- *Amplification*: no answer is longer than its question, for anybody.
- *Limits* and *blocks*: "Who is kept out" below.
- *Replay*: counters only go up; the last question again brings the last answer again, the same bytes, only to its own address. A cookie logs in once.
- *The game believes nothing*: only packets from the server's resolved address and port that answer the question under way, authenticated; the card goes through `khr_air_card`. The server has the same rules for cards (`clean_card`).
- *With the password and a recording* nothing opens: not the cards, not who the player is, nor with both lasting keys stolen later, for the passing ones are forgotten. A member cannot pass for another player or for the server.
- *Random numbers*: `khr_net_random` says whether the system gave any. Without them no knock, no login and no player's key is made, and the game says so.
- *What it does not do*: at the first meeting the game believes whatever server knows the password; who gets a login (by listening, or as a fake server at a first meeting, without the password) can try passwords on its gate at home, so a weak one falls ("Passwords" below);
  who steals the server's lasting key and has the password learns from recorded logins which players came, and with a player's public key (from such a recording, or the stolen book) can make a login that is accepted as that player's, since the server works out P·S with its own secret: that puts the player's
  session out and can bring them a hold-off, but opens no session, so no card can be read, written or deleted in their name; the password, `tag_key` and the servers' keys stand in `settings.txt` as they are, and who copies it is that player.
  A member can come back under a new `tag_key`; the remedy is a new password. No expert has looked at it.

**Who is kept out** (server: `Watch`, `Allowance`, `Bucket`). Only what a packet *proves* can lead to a block; what anybody can write on an envelope only runs into a limit.

| What | Proven by | From when | What follows |
|---|---|---|---|
| wrong passwords | the cookie: the sender receives at that address | 20 different ones in 10 minutes from one address, or 100 in a day | the address is blocked for 1 hour, then 4, 16, 24 |
| a player asks without a pause | the session's MAC and a new counter | past 10 questions at once and 2 a second: a point each | at 120 points in 10 minutes the player is held off for 10 minutes, then 40, 160, 640, a day |
| cards that are none | the same | 6 points each, so 20 cards | the same |
| logs in over and over | a login that was let in | 1 point each | the same |
| HELLO | nothing: the address can be forged | 30 at once and 3 a second for an address and port; 200 a second for an address and 5,000 for all; 5,000 of its own for each address that players came from | no answer to that packet, never a block |
| new players | a login with the password | 10 at once and 10 an hour from one address (`new_an_hour`); with `--shared` 20 at once and 10 an hour for all together | told FULL |
| LOGIN with one cookie | the cookie | 6 at once, one in 2 s after | the packet is not looked at |
| wrong passwords from all together | | 300, then one in 2 s; with `--shared` 100, then one in 10 s | until it stops only players who were here before get in |

- *Silence tells nothing by its time* (`quietly`). From a blocked address, and while very many are guessing, a right password waits, and each LOGIN, right or wrong, brings about one costly look, 20 a second at most: at the login that has waited longest, or at nothing. If only right ones cost something, a guesser would see it in how
  long the server takes for the next packet, and could try thousands a second; if wrong ones were charged to the address, 300 a second would keep a friend at the same address out (they did). At most 64 wait, 8 from one address; the game finds its answer when it says the LOGIN again a second later.
- *Who was here before* and has the right password gets in from a blocked address and while very many are guessing. A flood is another matter: 12,000 HELLOs a second with a friend's address on them (10 Mbit/s) leave some of the friend's six tries unanswered, and there is no rate from which on that could not be done. Somebody new with the right password meets the silence a wrong one meets, so a guesser learns nothing there.
- *What a blocked address sends counts nowhere*: not toward a longer block (a game with an old password asks on by itself) and not toward the limit for all, or one stranger could make every new player wait. To use that limit up takes some
  16 addresses that go on guessing.
- *The game is far from the block.* `khr_post.c` says a LOGIN six times in 12 s, the same bytes: that is one guess. Then it waits 60 s and more: 5 or 6 guesses in 10 minutes, and as the wait grows to five minutes some 270 in a day: a game left alone in Tag Mode with a mistyped password has its address blocked after eight hours or so, which its other players do not notice. A question comes every 5 s, or at once when a card was taken; said again it is the same packet
  and no new question. The fastest a game can log in again on a line that always breaks is every 22 s, 27 times in 10 minutes; two consoles with one `tag_key` that put each other out, at double speed, 108. 120 is above that. The tests play these patterns with
  up to 70 % lost and packets that come six times.
- *Somebody on the way* who sees a player's packets can send old ones again or make up some with the session's name: they are looked at before anything is counted and take nothing from the player. But who can read a player's CHALLENGE can guess in that address's name and have the
  address blocked; the player gets in all the same unless new.
- *Held off* is told as FULL, which the game shows as "The server is full." and asks again after a minute, later five. No packet had to change. A lasting block stays the host's.
- *With `--shared`* no address is blocked, for it is everybody's. One stranger who keeps guessing can then make new players wait; a new start of the server gives 100 guesses' room again.
- *Time.* A block counts on the clock nobody can set. `khrevita_tag_server.blocks.json` has its end by the calendar; read again, it lasts no longer than its own length, whatever the computer's clock says. A clock that is set (or a computer that slept) does not count as days in which
  players stayed away. A damaged file is put aside as `.damaged`, and the list starts empty. After seven quiet days the next block is a short one again.

**Everything has an end.** Watched addresses and watched players 4,096 each (when full, those not blocked go first), limits in tables of 4,096 or 65,536 places shared by a secret rule, 4,096 used cookies, 1,024 last wrong guesses, one session a player, `players` players (and 1,000 blocked by the host), 300 meetings remembered
for each. Log: 200 lines at once, 60 a minute, the rest counted, so several megabytes a day at worst for whoever keeps it in a file. Window: 1,000 lines wait while it stands still, the rest is counted. Files: 0.5 MB for 100 players who have all met, 15 MB for 1,000; written ten seconds apart at least and for no more than a fiftieth of the time.

**Under a flood** (`tools/tagflood.py`, the server and one process that sends without a pause, on a PC that was very busy with other work; one try each, so rough). Before any flood 29 MB:

| Flood | Sent a second | Dealt with | Of one core | A friend who was here gets in after | Has a card |
|---|---|---|---|---|---|
| junk | 227,000 | 191,000 | 49 % | at once | yes |
| HELLO from new addresses | 173,000 | 73,000 | 41 % | 2 s | yes |
| LOGIN with made-up cookies | 190,000 | 110,000 | 51 % | 1 to 3 s | yes |
| wrong LOGINs from the friend's own address, six for each cookie | 5,200 | all | 13 % | 1 s; the address is blocked | yes |
| wrong passwords from one address | 170 | all | 3 % | at once; the address is blocked | yes |
| LOGINs of somebody with the password from 100 addresses, right until the costly part is done | 116,000 | 36,000 | 39 % | at once | yes |
| a player who asks without a pause | 85 | all | 6 % | at once; the player is held off | yes |

Memory stayed at 29 MB. (The two slow senders spend their time on X25519 in Python.) What the server cannot do anything about: a flood that fills the home's line.

**Passwords.** The made-up one is 12 of 31 letters and digits: 7.9 * 10^17, 59 bits.
- *Asking the server*: one address gets some 100 tries before the day's limit and about 20 more after each block. However many addresses guess, 43,200 a day count (8,640 with `--shared`). Half of all made-up passwords would take 25,000,000,000 years. A list of the 10,000 most used passwords takes 6 hours, or a bit more than a day.
- *A recorded login*: no limit helps, only the 20,000 rounds of PBKDF2. A fast graphics card tries some 400,000 a second (reckoned from hashcat's published figures, not measured): some 28,000 years for half of the made-up ones, 28 with a thousand cards; under a second for the list of 10,000; 3 days for eight random small letters.
- `weakness` warns at each start of short ones, digits only, few different characters, keyboard rows, common words, and one word with or without something before or after it. It refuses none, so that a settings file that works goes on working, and it does not see all bad ones.

**The window** (`watched`, `typed`, `introduction`). With a terminal at both ends and in the foreground the server shows the password, this computer's address (asked of the system's routes, nothing is sent) and what to forward, names the players, and takes orders; a thread reads what is typed, and another writes (`Printer`), so that a window that stands still (Ctrl+S, a click into it on Windows) holds up nobody. An order by name counts only when no other player's name could be mistaken for it (`choose_one`). Otherwise it writes the log, without
names and password. Ctrl+C, SIGTERM, SIGHUP and, on Windows, the closed window (`SetConsoleCtrlHandler`, not tried on a real Windows) end the loop, which writes the files; what a killed server loses is ten seconds at most. The port is opened before any file is touched, so a second server changes nothing.
"Nobody from outside" goes by addresses that are not private: a router that puts its own address on what it forwards looks like nobody from outside.

**Checked** (Linux, this machine only):
- `post_test` (also with ASan and UBSan): the published examples of SHA-256, HMAC, PBKDF2 and X25519; addresses; another server's key, accepting it, a key that comes to nothing, no random numbers; loss to 50 %, delays, doubles; server and network that go and come back; wrong password, full, blocked; a server that floods; 2,000,000 hostile packets in a session, 200,000 cards from a server that lies.
- `tools/tests/test_tag_server.py`: the server's rules, limits, replays, its files, 60,000 hostile packets, some from a member; no answer in any test longer than its question; the blocks and attempts to abuse them: forged addresses, a friend locked out, full tables, clocks that jump, damaged files, restarts, the game's own patterns on bad lines; RFC 7748's vectors, a recording with the password, forged and altered logins; a window that stands still. On Python 3.8 and 3.14; 2.7, 3.4 and 3.7 say that they are too old.
- `post_test` and `air_test` on armhf (qemu, the Vita's flags).
- A libFuzzer harness on `khr_post.c` (ASan and UBSan), with a server that knows the password: two minutes, 9,600 sessions.
- `tools/tagservertest.py`: the running server and real sockets: a bad line, a new password and a new key, a server killed and started again, twenty players (380 of 380 meetings), names, deletion; and with `--rom` copies of the game: a letter from somebody who had left, two at once on a bad line, beside Wi-Fi, no server.

Not checked: the Vita, a real router, the way over the internet, Windows and macOS for the server.

## The clock

`port/runtime/khr_rtc.c` answers the real-time clock (PXI tag 5): challenges 12-14 (weekend, day, night:
`UpdateChallengeProgress_020bb57c`), the day a letter came, happiness (one point less every three hours,
`UpdateElapsedIntervals_020273d4`). Play uses the host's time. Headless runs have a clock only with `KHR_RTC=<date>T<time>`: with
one the game stamps the date into the save (P+0x277f-0x2784), which would change the older play tests' saves.

## Native bugs fixed on the way

| Where | Cause |
|---|---|
| opening the Avatar Menu crashed | the link left data globals without an address in their name (`gMenuStateTable`) outside their module's image, so the state table was one entry long; they now go where mwcc puts them (reverse source order) |
| opening a letter stopped | `func_ov015_02075034` has no US C: gap fill from the EU source; also the scan routine `func_ov015_02073e1c` |
| leaving Tag Mode stayed black | it waits for the wireless to end: `khr_wm.c` |
| dates 0/0/2000, day/night challenges | no real-time clock: `khr_rtc.c` |

## The save: `tools/savedit.py`

64 KiB: four signatures, then two slots of two identical copies of 0x3c18 bytes: magic, SHA-1 of the data, 0x3760 bytes of data.
`show`, `verify` and `edit IN OUT`: munny, EXP, level (Level Up chips put in the Stat Matrix), the room to resume in, chapter,
finished story, any flag, and the sector (letters, codes, challenges, names, highest floor cleared, happiness). It never writes to its
input. For a full sector:

    python3 tools/savedit.py edit my.sav full.sav --avatar-letters 90

## What was checked

`tools/floorbot.py` (`docs/port/input_scripts.md` "Live sessions") played all 100 floors one at a time with `KHR_CHEAT=god,strong`,
floor codes and challenges in turn, warping Sora where it found no way. 98 were cleared, among them every tenth floor and many of
each code; on 25 and 59 the bot got stuck (no crash; the game went on): `avatar8.txt` and `avatar9.txt` clear both, so all 100 have been cleared. That shows that floors load, fight, end and count, not that
every path can be walked, nor that fights are fair.

Without warps, as ordinary scripts in the play-test chain (`avatar1` to `avatar6`): a letter from Tag Mode with its scratch card;
floors 1-3, the rewards and a save; that save resumed for floors 4-6 (so each code once); 9 and 10; 95; 100. These use the same cheat.

On the Vita the same six scripts leave the same saves, byte for byte, and floor 70 (99 Shadows) holds 60 on the real clock (`docs/port/vita.md` "The story on the console").

`avatar7.txt` to `avatar10.txt` (from edited copies of the `awakening.txt` save):

- the challenges that look at the clock (kinds 12 to 14, records 30, 20 and 21): on a Saturday at noon "on the weekend" and "during the daytime" are met and "at night" is not; at ten in the
  evening "at night" is;
- a virus (bit 26 of the state word, `savedit.py edit --bits 0x13be5:1=1`): "VIRUS DETECTED" over the list, the floor plays and counts, and the virus is gone after it;
- the rewards after a floor: what is not open yet shows as "???", an Elixir for 10,000 SP (20,000 for the next one), the rest redeemed for EXP;
- a 91st letter: the oldest goes, the new one is floor 99, still 100 floors; "Remove this friend and floor?" leaves 98, and the save has them.

Not checked: what else a virus does on a floor, how a virus comes by itself, the sector's other rewards, how it sounds.
