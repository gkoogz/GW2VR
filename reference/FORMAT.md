# Writing an entry

The authoritative baseline is in [DAY-ZERO](DAY-ZERO.md). Read the pinned source with git show 1851bc7:path. Claims about experiments require their own pin. Write plain UTF-8 in chapters/<volume>.md, one or more topics in ascending numerical order. This literal example is illustrative only.

```
# SRC-01 | A specific decision at a frame boundary
> player | scene capture draw tx | NAT-01 TIME-01
@a P src/Addon.cpp 1-18,30-42
@b P CMakeLists.txt 1-12
@c B tools/Bench.py 1-22
@d W ms.present
@e E PKG26

## What the call can establish

CODE.point[a,b] One concise factual paragraph with identifiers and conditions.
SPEC.api[d] External API contract only.
RECORD.build[e] What the receipt actually established.

## How to falsify it

INFER.scope[a] State exactly which further deduction depends on that evidence.
CHECK.edge[a,c] Name preconditions, what to observe, and a failing outcome.
OPEN.gap[a] State a precise uncertainty and the evidence needed to settle it.
```

* Header ID pattern is A-Z followed by optional capital letters or digits, a hyphen and two or three digits. Title 64 characters or less if possible. Second line is scope, whitespace-separated terms and whitespace-separated related topic IDs. Use one scope from base, player, rig, history, mixed, design, operation. Links are typed by the target volume. Use existing topics or coordinate cross-volume links with the editor.
* Local letters identify evidence. A source anchor has a pin from data/edition.json, exact Git path and comma-separated positive inclusive line intervals. No spaces inside intervals. Use precise ranges and split non-contiguous logic. Limit each range to 180 lines and each key to four ranges. Use @a to @z. W points to a primary source ID in data/web.psv. E points to a receipt or experiment. Source records stay short. Never copy in private data.
* Claim ID is topic plus slash plus lowercase key. Key matches [a-z][a-z0-9-]*. Keep IDs permanent even when moving paragraphs. Every claim has one or more anchors from its own topic. Types CODE, SPEC, RECORD, MEASURE, REPORT, INFER, MATH, LIMIT, CHECK, OPEN, PROPOSE. CODE means the cited control flow, MEASURE requires scoped data, REPORT preserves an observation as reported. Do not promote a test case to a test pass. SPEC requires W. Distinguish history from current behavior. State units, frame of reference, confidence boundaries and negative cases. Each line after a section heading is one independently searchable paragraph. Separate paragraphs by a blank line. Use plain text and only optional inline backticks around identifiers. No Markdown tables or lists inside topics.
* Every substantial topic should give a precise mechanism, boundaries or failure behavior and a discriminating check or open question. Aim for 400-620 useful words across 8-14 claims, 2-4 subheadings and typically 4-9 proof keys per topic. Prefer a shorter exact entry over padding. Include numeric edge cases and specific names where source permits. No semicolons, colon-led labels or decorative filler in prose. No dates, numbers or implementation claims inferred from a filename. Split very different concerns rather than stretching a topic.
* Modifications remain additive. Never renumber existing keys. Preserve the evidence for a disputed interpretation and cross-reference the correcting event. The format and lifecycle procedures are also covered by the OPS volume.

## One shared ceiling

Budget the sum of the reference tree, reachable historical Git blobs attributable to that tree, all exports, auxiliary indexes, generated files, local evidence, retained copies and scratch. Use 50,000,000,000 bytes TOTAL. No separate quota for another contributor, branch or archive. Real test data remains in its authorized evidence store with its own additional safeguards. Link exact digests and derived observations. Do not import photo libraries, raw logs or video as default proof.

On the editorial workstation use python -B reference/tools/economy.py audit --source <growth> --output <growth> --scratch <growth> before work and audit again after it. Include temporary space, parallel authors, source control history and intermediate exports in the peak. Register additional evidence directories before ingest using retain. Release and ingest code must use economy.reserve and debit before writing. Reject incomplete inventories, redirection and over-budget forecasts. On a portable copy, the source subcommand checks a partial total only. A partial result cannot authorize an export on the workstation.

Store small self-contained facts with local source links. Do not erase a failed experiment to make room. Keep raw evidence separate, use stable causal and temporal identifiers, normalize repeated metadata and keep one immutable receipt per observation. Put issues with competing accounts under the same question and specify what would distinguish them. The prior-art check precedes new experiments. Control or reproduction is a reason only with an explicit gap, an acceptance rule and a stopping point.
