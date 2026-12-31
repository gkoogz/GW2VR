# GW2VR · portable system reference

Read locally. Choose one question, then one interface, then the cited claims and receipts. Check the installed binary against its receipt before applying any conclusion.

* **index.html** opens the complete local reader. Press / to search, Enter to follow the highlighted result and Escape to dismiss search. The address fragment links directly to a topic, claim, local proof, question, record or step. Pin links and original external publications require a connection. No local web server is needed.
* **GW2VR-Reference.pdf** has the same topics, stable keys, local proof locators, clickable indexes, diagrams and source catalogue. It is a print companion. The browser and JSON contain the full receipts and span-by-span source evidence. Where a proof has several source ranges the print link opens its first range.
* **lookup.py** and **reference.json** are enough for a small-context agent. The CLI only reads. Use Python 3.10 or newer. No Git checkout or network is needed in the portable directory.
* **reference.sqlite** contains the address index, typed edges, source intervals, evidence and an optional symbol catalogue at P. Open read-only. Queries may use FTS5.
* **pages.json** maps IDs to one-based print pages. For a claim, proof or step use the parent topic or diagram.
* **check.py**, **inventory.json** and **source-seal.json** verify the exported bytes and source identity. This is an integrity check, not authentication. Compare the seal against the intended Git edition independently.

## Short route

~~~text
python -B check.py
python -B lookup.py --questions "menu"
python -B lookup.py Q-021
python -B lookup.py IF-053
python -B lookup.py RELIEF@3
python -B lookup.py HUD-18/busy
python -B lookup.py "HUD-18*b"
python -B lookup.py --impact HudWindows.cpp:157
python -B lookup.py --json POP07
~~~

Asterisks are local to each topic. P is the day-zero player, Z is the later 0.9.51.27 installation receipt, D2 and D3 are subsequent candidates. A missing receipt or observation is an open gap. Traces marked as simulator work do not establish delivery on hardware.

## Narrow queries

~~~sql
SELECT id,title FROM search WHERE search MATCH '"HUD" AND "deferred"' ORDER BY rank LIMIT 8;

SELECT DISTINCT pin,claim,question FROM impact
WHERE path='src/HudWindows.cpp' AND first<=157 AND last>=157 ORDER BY pin,claim;

SELECT src,via,dst FROM edge WHERE src IN ('Q-024','HUD-20/independent','RELIEF@3');

SELECT id,minimum,avoid,measurement,decision FROM inquiry WHERE id='Q-021';

SELECT pin,path,name,first,last FROM symbol WHERE name LIKE '%beginPair%' LIMIT 10;
~~~

`node` stores each address. `edge` links topics to claims, claims to local evidence, local evidence to receipts or web entries, interfaces to both surfaces, and diagrams to steps. A code proof can cite several rows of `span`. Its interval digest is over the exact selected lines from the normalized text at that pin. The Git blob identifies the complete original file. A symbol or include is syntactic evidence. It says nothing about build selection, runtime frequency, cost or ownership by itself.

## Updating

Change the source under `reference/` in the checkout, following its constitution, format and update procedure. Keep historical seals immutable. Carry forward stable addresses, add observations and preserve earlier counterexamples. Build another edition after checking the allocation for both the new output and temporary work.

The edition workstation used Python with tree-sitter 0.23.2, tree-sitter-cpp 0.23.4, ReportLab 5.1.0 and PyMuPDF 1.28.2, SQLite with FTS5 and Node with structuredClone. The Windows font directory supplies segoeui.ttf, segoeuib.ttf and consola.ttf. The publisher accepts --fonts for a folder with those faces. Run the offline suite, a draft publication and the source seal check before publishing. Never add raw captures, local paths, installed binaries or generated copies to the Git source tree.
