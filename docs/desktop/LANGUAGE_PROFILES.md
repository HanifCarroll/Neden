# Study language profiles

Neden resolves the course language from the Subtitle language setting. With
Auto-detect, it uses the active subtitle track's language or the final language
suffix in the subtitle filename, such as `.nb.srt`. Without a matching profile
it uses the generic profile.

The desktop and hosted API build their study instructions from
`shared/language-profiles`. Each JSON file names aliases, allowable part kinds,
and what to teach. Turkish has dedicated examples and preserves the original
instructions and suffix validation. The generic profile omits word splits.
Other profiles verify that every part uses an allowed kind and spells the
original word when joined. Japanese and Korean can include a reading.

The `context.languageProfile` request field is optional. Requests from older
clients preserve their original instructions when the field is absent. Unknown
profile IDs use generic instructions.

The C++ and Worker tests check every rendered prompt against shared hashes.
The Worker also checks Turkish against the original pre-profile hashes. Run the separate provider smoke evaluation from `apps/api`:

```sh
bun --env-file /path/to/local-credential-file scripts/eval-language-profiles.ts
```

The evaluation sends synthetic test sentences and reports exact spelling and
reading availability. Each evaluation makes billable provider calls.
