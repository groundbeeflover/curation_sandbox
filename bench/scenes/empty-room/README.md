# The empty-room benchmark scene

The blueprint's smallest benchmark scene (section 6): one room, one work, one light. The frame-time
budget of the Standard tier holds on it: at most 8 ms at the 95th percentile at 1920 x 1080 on the
Radeon 780M (`bench/budgets.json`, M1 exit criterion 9). `cs-bench` measures it:

```sh
./build/release/apps/cs-bench/cs-bench bench/scenes/empty-room --tier standard --size 1920x1080 \
    --frames 600 --out build/bench/empty-room.json
python3 scripts/perf-compare.py build/bench/empty-room.json --budgets bench/budgets.json \
    --baseline bench/baselines/radeon-780m/empty-room-standard.json --milestone M1
```

It is a project folder: `project.json` holds the document, and `assets/` the one photograph, named
by its SHA-256. Its contents are those of `tests/scenes/skeleton/` (its README gives every number):
a gallery 6 x 4 m and 3.5 m high, the test chart (0.73 x 0.92 m, framed) in the middle of wall A,
one 800 lm generic spot on a ceiling track aimed at it, and one viewpoint opposite the chart at eye
height. It is a copy rather than a link so that the tests can change the skeleton without moving
the benchmark: a baseline compares only like with like, so a change to this scene needs new
baselines (`bench/baselines/<machine>/empty-room-<tier>.json`) in the same pull request.

`cs-bench` walks the viewpoint along its scripted path (`apps/cs-bench/bench.hpp`): it sways
0.25 m to each side and turns 15 degrees each way about the vertical, once over the run.
