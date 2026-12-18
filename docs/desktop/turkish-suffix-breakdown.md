# Turkish suffix breakdown prompts

Use when changing the word-line or explanation prompts that split a Turkish word into stem and suffix parts.

## Rules for each part

- One part carries exactly one suffix. Never combine two suffixes in one part (for example `ysam` or `larını`), because the learner then sees a label that fits neither piece.
- Label each part with its own meaning (past, if, I, plural, their, object).
- Kind link is only a buffer consonant with no meaning of its own (in Turkish: y, n, s, ş). Possessive and case vowels (ü in üstüne, ı in kitaplarını) are suffixes, not links.
- Keep the example set small (for example okumadıysam and kitaplarını) so the prompt stays short; the word batch can carry up to 64 words.

## The word batch and parts

- Ask for `parts` on every word-line entry (`[]` for a word without suffixes) and keep main's "write the requested word first, then every other item in words once". A sentence like "gloss only this word" makes the model return just the clicked word, and making `parts` optional leaves most other words without parts.
- Even with that wording, gpt-5.4-mini returned a short batch on about a quarter of lines. The app fetches a missing word, or an entry without `parts`, alone once, so don't tune the prompt further for this.
- Models sometimes write each part as an object `{text, meaning, kind}` instead of a triple; the validator accepts both.
- Long words (`Gelemeyeceğini`, `çıkamadığımız`) often come back misspelled across their pieces, and the row is then dropped by design.

## Joining repeated glosses

- Join two adjacent parts only when they are the same stem, or when the joined letters form one supported suffix shape (`ı` + `m` → `ım`) and the meanings match or the vowel's meaning appears in the other part's gloss. Two same-meaning suffix pieces whose joined text is not one known shape stay separate and the row is dropped. A `ğ` link after a suffix is counted before the join, so `ece · ğ · i` keeps its row. Never join on repeated glosses alone: `ım (I)` followed by `ım (I)` is one suffix, but two unrelated pieces with the same gloss are not.
- Reject frozen words (`vallahi`, `hiçbir`, `değil`) before any join. Their pieces look like suffixes but are one lexical unit, and a join there produces wrong rows such as `Vallah · i`.
- A part with a fused two-suffix spelling (two shapes in one piece, two content meanings) fails validation. A one-piece fusion that the model labels as a single meaning passes.

## Measuring coverage

- Measure from live runs on sets that the rules were not tuned on. Rescoring stored replies with new rules is a useful check, but it can't show the model's behaviour under the new prompt.
- Expect the word card and the Breakdown to diverge: an empty `parts: []` on a suffixed word is treated as unsuffixed and gets no retry, so one bad run can land below 98% on the word card while the Breakdown holds.
- Confirm the C++ replay matches the Python reference reader on every stored reply and on the streaming prefixes before trusting the C++ numbers.

## Checking a prompt change

- Run the changed prompts live against the model on at least three lines with suffixes before shipping. Compare each part against the expected split, not just whether the row validates.
- Keep the desktop prompts and the hosted copy identical in wording, then update their snapshot tests.
