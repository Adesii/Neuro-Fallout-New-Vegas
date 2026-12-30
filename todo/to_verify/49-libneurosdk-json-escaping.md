# 49 - Fix JSON string escaping upstream in libneurosdk

Status: to verify
Area: `libs/libneurosdk` submodule (`src/neurosdk.c`), upstream https://github.com/Adesii/libneurosdk
Source: designer, 2026-11-08, after the "Invalid escape character x" rejection of a container listing
Related: commit 97d7830 (the plugin-side workaround, `src/Context/WireText.*`), `40-container-open-poke.md`

## Problem
libneurosdk builds its JSON by hand and two parts of it produce invalid JSON (pinned at `355a4a4`):
1. `escape_string` (`src/neurosdk.c`, about line 142) writes every byte below 32 or above 126, other than `\n`, `\r`
   and `\t`, as `\xNN`. JSON has no `\x` escape, so the server drops the whole message ("Failed to parse JSON:
   SyntaxError: JSON Parse error: Invalid escape character x"). This hits every non-ASCII character, even valid UTF-8:
   each byte of a multi-byte character becomes its own `\xNN`.
2. The actions/force `query` is put into the JSON with `"query":"%s"` as it is, without `escape_string`
   (about line 960), so a quote, backslash or newline in a query breaks the message.
   The game name at context creation, context messages, action names and descriptions, force state and action result
   messages all go through `escape_string`; schemas are passed in as ready JSON.

The plugin works around both: everything it sends is folded to ASCII (`WireText::ToAscii`) and the force query is
JSON-escaped first (`WireText::ToJsonStringBody`). See the note in `.claude/skills/neuro-fnv-actions/SKILL.md`.

## Fix (upstream, in the fork)
1. `escape_string`: copy bytes >= 0x80 through unchanged (the caller supplies UTF-8), write control characters
   below 0x20 as `\u00XX` (keep the short forms `\n`, `\r`, `\t`, and add `\b` and `\f`), and leave 0x7F as it is or
   write it as `\u007f`. The output buffer stays `len * 6 + 1` at most (`\u00XX` is six bytes; today it is `len * 4`).
2. Escape the force `query` with `escape_string` like `state`.
3. Optionally reject or replace invalid UTF-8 in `escape_string`, so a caller passing raw Windows-1252 gets an error or
   U+FFFD instead of a message the server rejects for another reason.
4. A test or example in the library that sends a context with a quote, a backslash, a control character and a
   multi-byte UTF-8 character, and checks the JSON parses.

## Then in this repo
- Bump the submodule (and `SDK_JSON_SHA256` in `tools/lib/env.sh` if `vendor/json.h` changed, per CLAUDE.md).
- Decide what stays of the workaround. The game's own strings are Windows-1252, so they still need converting: to
  UTF-8 instead of ASCII (keeps the real characters, "Tæles" stays "Tæles") or keep folding to ASCII (simpler for Neuro
  and the name search). Drop `ToJsonStringBody` for the query, or it gets escaped twice.
- Update the SKILL.md note and `WireText.hpp`'s comment to the new state.

## Done when
The fork escapes all strings into valid JSON, the submodule is bumped, and a container holding "Tæles of Chivalrie"
sends its listing without a server error, with the workaround reduced to the Windows-1252 conversion.

## Additional upstream libneurosdk bugs (audit, 2026-12-12)
Found while auditing `libs/libneurosdk/src/neurosdk.c` (pinned at `355a4a4`) against `VedalAI/neuro-sdk` (`0cad33a`);
none of these can be fixed inside this repo while `libs/libneurosdk` stays read-only:
1. **`speech_finished` / `actions/reregister_all` / unknown S2C commands trigger sticky disconnect (`neurosdk.c:304-313, 512, 670-674`):**
   `parse_s2c_json` only accepts `"action"` and `"startup"`, returning `NeuroSDK_UnknownCommand` for anything else
   (violating `SPECIFICATION.md:33-34` and breaking on the standard `speech_finished` S2C command and `Randy`'s
   `actions/reregister_all`). Worse, `neurosdk_context_poll` never clears `context->conn_err`, so the error is sticky
   and forces a full reconnect.
2. **Valid incoming UTF-8 rejected as `NeuroSDK_ReceivedBinary` (`neurosdk.c:502-509`):**
   `MG_EV_WS_MSG` checks `!isprint((unsigned char)buf[i]) && !isspace(...)` instead of the WebSocket binary opcode
   flag (`wm->flags & 0x0F`), so any multi-byte UTF-8 character from Neuro triggers a sticky `NeuroSDK_ReceivedBinary`
   error and disconnect.
3. **Unescaped `action/result.id` (`neurosdk.c:1003`):**
   Formatted directly into `"id":"%s"` without `escape_string`. Worked around in `src/NeuroSDK.cpp` via
   `WireText::ToJsonStringBody(id)` (drop alongside the `query` workaround once fixed upstream).
4. **Silent mid-send disconnects (`neurosdk.c:1035-1038`):**
   `neurosdk_context_send` runs `mg_mgr_poll` twice and returns `NeuroSDK_None` without surfacing `conn_err` or a
   disconnect triggered during those polls.
5. **Memory leaks on destroy/reconnect (`neurosdk.c:360-383, 630-648`):**
   `neurosdk_context_destroy` does not free `session_id`, `character_id`, `character_display_name`, or queued
   `pending_messages` strings.

## Result

Implemented in the `Adesii/libneurosdk` fork and integrated into `neuro-FNV`:

### `libs/libneurosdk` (`Adesii/libneurosdk`)
- `0e1079e`: Added `NeuroSDK_MessageKind_SpeechStarted`, `NeuroSDK_MessageKind_SpeechEnded`, S2C
  `NeuroSDK_MessageKind_SpeechFinished`, `neurosdk_speech_reply_e` (defaulting to `Maybe = 0`), and
  `actions_force.silent` (`bool`, default `false`).
- `0166cea`:
  - Rewrote `escape_string` to emit valid RFC 8259 escapes (`\b`, `\f`, `\n`, `\r`, `\t`, `\u00XX` for other control
    bytes and `0x7F`), preserve valid multi-byte UTF-8, and replace invalid UTF-8 bytes with `U+FFFD`.
  - Escaped `actions/force.query`, `action/result.id`, and `make_array` elements; fixed zero-action `actions/register`
    buffer sizing and error-path leaks.
  - Checked binary frames via `(wm->flags & 0x0F) == WEBSOCKET_OP_BINARY` so valid UTF-8 S2C messages are accepted, and
    stopped zeroing `c->recv.len` so pipelined WebSocket frames are not dropped.
  - Silently ignored unrecognized S2C commands per `API/SPECIFICATION.md`, cleared `conn_err` on consumption, surfaced
    mid-send disconnects from `neurosdk_context_send`, and freed session/queued memory on destroy and repeated startup
    acknowledgements.

### `neuro-FNV`
- Pointed `.gitmodules` to `https://github.com/Adesii/libneurosdk` and bumped the `libs/libneurosdk` submodule pointer to
  `0166cea` (`vendor/json.h` unchanged; `SDK_JSON_SHA256` still matches).
- Removed `WireText::ToJsonStringBody` (`src/Context/WireText.*`, `tests/WireTextTests.cpp`) and dropped the
  double-escaping workarounds in `src/NeuroSDK.cpp` (`ForceActions` now uses `WireText::ToAscii(rawQuery)` with explicit
  `.silent = false`; `SendActionResult` passes `id` verbatim). Retained `WireText::ToAscii` for Windows-1252 decoding
  and `NameSearch` consistency.
- Updated `NeuroSDK::PollMessages()` so transient non-fatal poll errors log a warning without tearing down a still-open
  connection, and updated `.claude/skills/neuro-fnv-actions/SKILL.md` and `WireText.hpp` comments.

### Checks run (not in-game verification)
- `libneurosdk` static Release, shared Release, and Debug ASan/LSan/UBSan loopback runs (zero leaks).
- `bash tools/test.sh` (host unit tests) and `just debug` (MSVC x86 Debug build of `neuro-fnv.dll`).
- `bash tools/cloud-setup.sh --check` (ready).

### Playtest (designer, 2026-12-30)
- **Verified in game:** JSON string escaping works cleanly (items 1–3 below).

### Unverified / remaining manual checks
- Fork commits (`0e1079e` and `0166cea`) must be pushed to `https://github.com/Adesii/libneurosdk` before fresh clones or
  Cloud setups can fetch the bumped submodule commit.
- Remaining live transport checks with Randy / Neuro server in FNV:
  1. ~~Open a container containing "Tæles of Chivalrie" (or an item with non-ASCII / quote characters) and confirm the
     server accepts the listing with no JSON parse error.~~ (verified 2026-12-30)
  2. ~~Trigger a forced action whose `query` contains quotes or newlines (e.g., dialogue/message popup/confirm quest) and
     verify the server parses it cleanly with no double-escaped `\"` or `\\n` visible to Neuro.~~ (verified 2026-12-30)
  3. ~~Complete an action and verify `action/result` is matched and accepted (including any action id containing special
     characters).~~ (verified 2026-12-30)
  4. Have the server send a `speech_finished`, an unknown command (e.g., `actions/reregister_all`), or a UTF-8 action
     payload and confirm `NeuroSDK::PollMessages` stays connected without forcing a reconnect.
  5. Stop/restart the Neuro server mid-session and confirm mid-send disconnect triggers a clean reset and reconnect with
     no crash on `neurosdk_context_destroy`.
