# Project context

[Documentation index](../README.md)

Planning, funding discussion drafts and historical notes. The active implementation backlog lives in the repository’s categorized AGENTS roadmaps; the original trech-roadmap.md is reference-only.

## Introduce TRECH to a new collaborator

Start with the [collaborator presentation](../TRECH-collaboration-presentation.pptx). It
explains the multi-scale research goal, gives examples with their evidence and limits, and
points to a first run and contribution paths. The PowerPoint speaker notes link to the
repository sources behind the slides. Use the [first-run guide](../first_run.md) for a
hands-on walkthrough and the [contributor handbook](../../AGENTS.md) to find the owning
workstream, tests and open work.

To keep the next piece of work evenly spread across the project, the root
[`AGENTS.md`](../../AGENTS.md#the-roadmap-12-implementations-to-do-bucket) holds a bucket of 12
open roadmap items: 5 high (P1), 4 medium (P2) and 3 low (P3) priority, drawn at random with no two
from the same roadmap. When one lands, its slot is refilled by another random draw at the same
priority. For example, `python3 scripts/draw_roadmap_bucket.py --draw P2` prints a replacement row,
and `python3 scripts/draw_roadmap_bucket.py --check` confirms every slot is still open.

## Keeping the documentation current

When you change TRECH’s code or how the project works, update the documentation in the
same change. Use the [documentation index](../README.md) to find the relevant guide or
reference. Explain what changed, why it matters and how a reader can use or verify it.
If you add or move a page, update its topic index and related links.
[Contributor workflow](../../AGENTS/project/AGENTS.md#docs--docs)

Refresh the deck when a change affects a capability, evidence claim, limitation or
contribution path it presents. Before using it for an introduction, compare the status slides
with the current [validation reports](../validation/README.md), [scenario catalog](../scenarios/catalog.md),
[Studio guide](../../studio/README.md) and [active roadmap](../../ROADMAP.md). Update the relevant
slides and source links in their notes, date the revised cover and check the rendered deck.

## Files

| Document or asset | Purpose |
| --- | --- |
| [Collaborator presentation](../TRECH-collaboration-presentation.pptx) | Maintained introduction to TRECH’s design, evidence, current status and contribution paths. |
| [Author notes](AUTHOR_NOTES.md) | Original author context. |
| [Research funding discussion](investors-presentation.md) | Draft presentation with explicit planning assumptions and prospective contacts. |
| [Historical implementation notes](notes.md) | Dated design discussion, including retired artifact names. |
| [Original roadmap concept](trech-roadmap.md) | Reference-only initial concept; active work is tracked in AGENTS roadmaps. |
