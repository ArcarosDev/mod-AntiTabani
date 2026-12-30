# AntiTabani for AzerothCore

**Arcaros** · WotLK · `1.2.0-rc.1` · [Configuration](conf/AntiTabani.conf.dist) · [License](LICENSE) · [Attribution](NOTICE.md)

An independent AzerothCore module for scheduling PvP queues and flagging repeated one-sided kills. It can warn, disconnect, request temporary account bans and apply optional PvP penalties without a GM command. It does not establish intent or detect every form of win trading.

> **Before installing:** the supplied configuration logs suspicions without punishing players, but blocks new Arena and Battleground joins from 22:00 to 10:00 at UTC+03:30. To leave queues unrestricted, change `BG.Mode` and `Arena.Mode` to `0` and keep child schedules inherited. All keys use the `AntiTabani.` prefix.

## Installation

1. Place the repository contents in `azerothcore-wotlk/modules/mod-AntiTabani/`. The `src` folder must be directly inside this directory. Remove older copies first.
2. Reconfigure CMake with modules enabled, build and install `worldserver`. Copy `conf/AntiTabani.conf.dist` to `AntiTabani.conf` in the installed module configuration directory. Keep the `[worldserver]` section.
3. Optional: import [characters.sql](database/characters.sql) into the **Characters** database before setting `AntiTabani.AuditSQL = 1`. No schema is required for detection or schedules.
4. Start on a disposable realm. Verify the startup log and `.tabani status`. Check the effective time zone and attempt a join on each side of a schedule boundary.

## Queue calendar

Each queue supports an overnight interval, a fixed UTC offset and weekday overrides. Priority: manual group override, queue weekday, queue default, group weekday, group default. Overriding a day replaces that calendar day's entire schedule. Invalid schedules fail open. No daylight saving adjustment is made.

Example private response: `WSG is closed. Opens Sat 10:00 UTC+03:30 (in 1h 15m, rounded up).` A manual closure reports that there is no scheduled reopening. Public announcements are separate. Gating does not cancel existing invitations or matches, or edit the random map pool.

## Detection and automatic response

The detector groups kills by suspect account, target account and zone. Rated Arena also separates suspect teams and counts distinct nonzero instances per run. Skirmish kills are excluded. Recent direct counter-damage breaks a run. Staff and sessions with empty or headless addresses are excluded; this is not a complete bot classifier. A strike requires a full qualifying episode, not a single kill. Reloading configuration or restarting clears active evidence, pending decisions and overrides.

Use mode `0` to review, `1` to warn, `2` to escalate to kicks or `3` to include temporary account bans. A kick or ban **decision** can also trigger optional deductions. They are not conditional on a successful ban. No command is required. The target is the suspected killer, not the victim.

### Opt-in staging example

Replace the corresponding keys in the existing config; do not append duplicate keys. These are example values, not validated thresholds for a live realm.

```ini
AntiTabani.Mode = 3
AntiTabani.KickAt = 2
AntiTabani.BanAt = 4
AntiTabani.BanHours = 24
AntiTabani.PenaltyAt = 3
AntiTabani.HonorLoss = 500
AntiTabani.RemoveFromBG = 1
AntiTabani.ArenaPointLoss = 25
AntiTabani.TeamRatingLoss = 10
```

Here strike 1 warns, strike 2 kicks, strike 3 kicks with applicable extras, and strike 4 requests a temporary ban with applicable extras. Subsequent qualifying strikes can repeat penalties. BG removal is separate from disconnect. Currency deductions require the same character still present in the same instance and are capped at the current balance. Offline, stale or mismatched player jobs can be skipped.

Team rating is separate: a qualifying winning team can lose rating once per match, including when the player has disconnected. The world update pairs the match result with the strike, accepting either callback order. Pending claims expire after one hour and results after one minute. Only team rating is changed, not MMR or personal rating. The module does not rebuild ladder ranks. Draws and losing teams do not receive this additional rating deduction. Team penalties also affect innocent teammates. **There is no automatic rollback or atomic transaction covering these actions.** Keep backups and establish an appeal process.

## Administration and audit

In-game administrator commands are optional:

- `.tabani status` — inspect active policy and queues.
- `.tabani queue arena close` — replace `arena` with `bg` or `close` with `open` / `auto`.
- `.tabani history 0` — list active suspects; replace zero with an account ID to filter.
- `.tabani reset 1524` — clear suspect evidence and pending actions, not historical rows or existing bans.
- `.tabani deduct 1524 500 25 CONFIRM` — deduct 500 Honor and 25 Arena Points from the selected character after verifying its account.

SQL stores planned decisions and rated match observations, not receipts. Rating snapshots may precede the module deduction. Inspect worldserver logs and verify persisted balances separately. [review.sql](database/review.sql) reports repeated team pairings. For local log analysis use `python3 tools/review.py Server.log --db review.sqlite3`. Restrict access to logs and account identifiers. Do not commit realm data.

## Release checks

Run `python3 tests/check.py` with GCC and C++20 on Linux. The local adapter uses substitutes. The forced-stop test targets a standalone stress process, not worldserver. Run **Actions → AntiTabani checks → Run workflow** for the pinned Core and Playerbots build jobs. Push checks alone do not build worldserver.

Before deployment, test ordinary competitive matches and repeated one-sided kills with disposable accounts. Verify staff exemptions, reloads, queue denial times, SQL, disconnects, ban expiry, point persistence after relog, draws, winner-only deductions, rank displays and restart behavior. Real Core builds and live realm compatibility are not certified by this release candidate.
