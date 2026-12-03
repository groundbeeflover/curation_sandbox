# SPDX-License-Identifier: Apache-2.0
"""Tests for scripts/perf-compare.py. Run: python3 -m unittest discover -s scripts/tests"""

import contextlib
import copy
import importlib.util
import io
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "scripts" / "perf-compare.py"
spec = importlib.util.spec_from_file_location("perf_compare", SCRIPT)
perf = importlib.util.module_from_spec(spec)
sys.modules["perf_compare"] = perf
spec.loader.exec_module(perf)

BUDGETS = {
    "budgets": [
        {"metric": "frame_time_p95_s", "limit": 0.008, "unit": "s", "scene": "empty-room",
         "tier": "standard", "hardware": ["radeon-780m"], "size": [1920, 1080],
         "enforced_from": "M1"},
        {"metric": "gpu_memory_bytes", "limit": 1.5e9, "unit": "bytes", "scene": "empty-room",
         "tier": "standard", "hardware": ["any"], "enforced_from": "M2"},
        {"metric": "lux_refresh_time_s", "limit": 1.0, "unit": "s", "scene": "empty-room",
         "tier": "standard", "hardware": ["ryzen-7-8840u"], "enforced_from": "M1"},
        {"metric": "frame_time_p95_s", "limit": 0.001, "unit": "s", "scene": "gallery-50",
         "tier": "standard", "hardware": ["any"], "enforced_from": "M1"},
    ]
}

RESULT = {
    "schema": 1,
    "scene": "empty-room",
    "tier": "standard",
    "size": [1920, 1080],
    "frames": 600,
    "machine": "radeon-780m",
    "cpu": "ryzen-7-8840u",
    "device": {"name": "AMD Radeon 780M (RADV PHOENIX)", "type": "integrated",
               "driver": "Mesa 25.2.4", "api_version": "1.3.296"},
    "git_revision": "6656a51",
    "metrics": {
        "frame_time_p50_s": 0.004,
        "frame_time_p95_s": 0.005,
        "gpu_time_p95_s": 0.003,
        "gpu_memory_bytes": 400e6,
        "process_memory_bytes": 300e6,
        "load_time_s": 0.5,
    },
}


def with_metrics(base, **metrics):
    data = copy.deepcopy(base)
    data["metrics"].update(metrics)
    return data


class Run:
    """Writes the inputs to a temporary folder and runs the script's main() on them."""

    def __init__(self, test):
        folder = tempfile.TemporaryDirectory()
        test.addCleanup(folder.cleanup)
        self.dir = Path(folder.name)

    def write(self, name, data):
        path = self.dir / name
        path.write_text(data if isinstance(data, str) else json.dumps(data), encoding="utf-8")
        return path

    def __call__(self, result=RESULT, budgets=BUDGETS, baseline=None, milestone="M1",
                 baseline_path=None):
        args = [str(self.write("result.json", result)),
                "--budgets", str(self.write("budgets.json", budgets)), "--milestone", milestone]
        if baseline is not None:
            args += ["--baseline", str(self.write("baseline.json", baseline))]
        elif baseline_path is not None:
            args += ["--baseline", str(baseline_path)]
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = perf.main(args)
        return code, out.getvalue() + err.getvalue()


def row(output, metric):
    """The table rows of a metric, as lists of cells."""
    rows = [line for line in output.splitlines() if line.startswith(f"| {metric} ")]
    return [[cell.strip() for cell in line.strip("|").split("|")] for line in rows]


class Verdicts(unittest.TestCase):
    def setUp(self):
        self.run = Run(self)

    def test_pass_prints_the_table_and_exits_0(self):
        code, out = self.run(baseline=RESULT)
        self.assertEqual(code, 0, out)
        header = row(out, "metric")[0]
        self.assertEqual(header, ["metric", "budget", "baseline", "now", "change", "verdict"])
        frame = row(out, "frame_time_p95_s")[0]
        self.assertEqual(frame, ["frame_time_p95_s", "8.00 ms", "5.00 ms", "5.00 ms", "+0.0%",
                                 "pass"])
        # Every measured metric gets a row, with or without a budget.
        for metric in RESULT["metrics"]:
            self.assertEqual(len(row(out, metric)), 1, metric)
        self.assertEqual(row(out, "gpu_memory_bytes")[0][1:4],
                         ["1.50 GB", "400.0 MB", "400.0 MB"])

    def test_an_enforced_budget_exceeded_fails(self):
        code, out = self.run(with_metrics(RESULT, frame_time_p95_s=0.0081), baseline=RESULT,
                             milestone="M1")
        self.assertEqual(code, 1, out)
        self.assertIn("FAIL: over budget", row(out, "frame_time_p95_s")[0][5])

    def test_a_budget_enforced_before_the_milestone_still_counts(self):
        code, out = self.run(with_metrics(RESULT, gpu_memory_bytes=1.6e9), milestone="M3")
        self.assertEqual(code, 1, out)
        self.assertIn("FAIL: over budget", row(out, "gpu_memory_bytes")[0][5])

    def test_the_limit_itself_is_within_budget(self):
        code, out = self.run(with_metrics(RESULT, frame_time_p95_s=0.008))
        self.assertEqual(code, 0, out)

    def test_a_budget_not_yet_enforced_is_reported_but_does_not_fail(self):
        over = with_metrics(RESULT, gpu_memory_bytes=1.6e9)
        code, out = self.run(over, milestone="M1")
        self.assertEqual(code, 0, out)
        verdict = row(out, "gpu_memory_bytes")[0][5]
        self.assertIn("over budget", verdict)
        self.assertIn("enforced from M2", verdict)
        self.assertNotIn("FAIL", verdict)

        code, out = self.run(milestone="M1")
        self.assertEqual(code, 0, out)
        self.assertIn("within budget, enforced from M2", row(out, "gpu_memory_bytes")[0][5])

        code, out = self.run(over, milestone="M2")
        self.assertEqual(code, 1, out)

    def test_more_than_10_percent_worse_than_the_baseline_fails(self):
        # A metric with no budget: only the baseline judges it.
        code, out = self.run(with_metrics(RESULT, gpu_time_p95_s=0.00333), baseline=RESULT)
        self.assertEqual(code, 1, out)
        cells = row(out, "gpu_time_p95_s")[0]
        self.assertEqual(cells[1:5], ["-", "3.00 ms", "3.33 ms", "+11.0%"])
        self.assertIn("FAIL", cells[5])
        self.assertIn("baseline", cells[5])

    def test_a_regression_fails_even_within_budget(self):
        code, out = self.run(with_metrics(RESULT, frame_time_p95_s=0.0058), baseline=RESULT)
        self.assertEqual(code, 1, out)
        verdict = row(out, "frame_time_p95_s")[0][5]
        self.assertIn("baseline", verdict)
        self.assertNotIn("over budget", verdict)

    def test_up_to_10_percent_worse_and_any_improvement_pass(self):
        code, out = self.run(with_metrics(RESULT, gpu_time_p95_s=0.0033, load_time_s=0.1),
                             baseline=RESULT)
        self.assertEqual(code, 0, out)
        self.assertEqual(row(out, "load_time_s")[0][4], "-80.0%")

    def test_a_missing_baseline_file_compares_only_with_the_budgets(self):
        missing = self.run.dir / "radeon-780m" / "empty-room-standard.json"
        code, out = self.run(baseline_path=missing)
        self.assertEqual(code, 0, out)
        self.assertIn("no baseline", out)
        self.assertEqual(row(out, "frame_time_p95_s")[0][2:5], ["-", "5.00 ms", "-"])
        # The budgets are still enforced.
        code, out = self.run(with_metrics(RESULT, frame_time_p95_s=0.009), baseline_path=missing)
        self.assertEqual(code, 1, out)

    def test_a_missing_baseline_anywhere_else_is_a_mistake(self):
        for wrong in (self.run.dir / "radeon-780m" / "empty-room-standrd.json",
                      self.run.dir / "iris-xe" / "empty-room-standard.json"):
            with self.subTest(path=wrong):
                code, out = self.run(baseline_path=wrong)
                self.assertEqual(code, 2, out)
                self.assertIn("radeon-780m/empty-room-standard.json", out)

    def test_a_baseline_of_zero_fails_on_growth_past_the_floor_and_says_new(self):
        code, out = self.run(baseline=with_metrics(RESULT, gpu_memory_bytes=0))
        self.assertEqual(code, 1, out)
        cells = row(out, "gpu_memory_bytes")[0]
        self.assertEqual(cells[2:5], ["0.0 MB", "400.0 MB", "new"])
        self.assertIn("FAIL: more than 16 MiB above the baseline of 0", cells[5])
        self.assertIn("gpu_memory_bytes 400.0 MB against 0.0 MB in the baseline", out)

    def test_no_baseline_argument_compares_only_with_the_budgets(self):
        code, out = self.run()
        self.assertEqual(code, 0, out)
        self.assertEqual(row(out, "frame_time_p50_s")[0][2:6], ["-", "4.00 ms", "-", "-"])

    def test_a_metric_missing_from_the_baseline_is_not_compared(self):
        baseline = copy.deepcopy(RESULT)
        del baseline["metrics"]["load_time_s"]
        code, out = self.run(with_metrics(RESULT, load_time_s=5.0), baseline=baseline)
        self.assertEqual(code, 0, out)
        self.assertEqual(row(out, "load_time_s")[0][2:5], ["-", "5.00 s", "-"])

    def test_a_metric_the_run_did_not_measure_is_reported_without_failing(self):
        # In the baseline but not in this run: a row says so.
        dropped = copy.deepcopy(RESULT)
        del dropped["metrics"]["gpu_time_p95_s"]
        code, out = self.run(dropped, baseline=RESULT)
        self.assertEqual(code, 0, out)
        self.assertEqual(row(out, "gpu_time_p95_s")[0][1:6],
                         ["-", "3.00 ms", "-", "-", "not measured"])
        # An enforced budget that applies to this run, measured by a run of its own (--lux).
        cells = row(out, "lux_refresh_time_s")[0]
        self.assertEqual(cells[1:6], ["1.00 s", "-", "-", "-", "not measured"])


class WhichBudgetsApply(unittest.TestCase):
    def setUp(self):
        self.run = Run(self)

    def test_a_budget_for_other_hardware_does_not_apply(self):
        other = with_metrics(RESULT, frame_time_p95_s=0.009)
        other["machine"] = "iris-xe"
        code, out = self.run(other)
        self.assertEqual(code, 0, out)
        self.assertEqual(row(out, "frame_time_p95_s")[0][1], "-")

    def test_any_hardware_applies_everywhere(self):
        lavapipe = with_metrics(RESULT, gpu_memory_bytes=1.6e9)
        lavapipe["machine"], lavapipe["cpu"] = "llvmpipe", "xeon-8370c"
        code, out = self.run(lavapipe, milestone="M2")
        self.assertEqual(code, 1, out)

    def test_a_budget_on_the_cpu_matches_the_cpu(self):
        result = with_metrics(RESULT, lux_refresh_time_s=1.2)
        code, out = self.run(result)
        self.assertEqual(code, 1, out)
        result["cpu"] = "core-i7-1165g7"
        code, out = self.run(result)
        self.assertEqual(code, 0, out)

    def test_a_budget_at_another_size_does_not_apply(self):
        small = with_metrics(RESULT, frame_time_p95_s=0.009)
        small["size"] = [320, 180]
        code, out = self.run(small)
        self.assertEqual(code, 0, out)
        self.assertEqual(row(out, "frame_time_p95_s")[0][1], "-")

    def test_a_budget_for_another_scene_or_tier_does_not_apply(self):
        # The gallery-50 budget of 1 ms would fail every run here.
        code, out = self.run()
        self.assertEqual(code, 0, out)
        # No budget names the raytraced tier of empty-room either: nothing is checked.
        raytraced = copy.deepcopy(RESULT)
        raytraced["tier"] = "raytraced"
        code, out = self.run(raytraced)
        self.assertEqual(code, 3, out)
        self.assertEqual(row(out, "frame_time_p95_s")[0][1], "-")


class NothingChecked(unittest.TestCase):
    """A run that no budget applies to, with no baseline to compare with, passes nothing: exit 3."""

    def setUp(self):
        self.run = Run(self)

    def assert_nothing_checked(self, out):
        self.assertIn("nothing was checked", out)
        self.assertNotIn("pass:", out)
        self.assertNotIn("FAIL", out)

    def test_no_applicable_budget_and_no_baseline_exits_3(self):
        raytraced = dict(copy.deepcopy(RESULT), tier="raytraced")
        code, out = self.run(raytraced)
        self.assertEqual(code, 3, out)
        self.assert_nothing_checked(out)
        # The table is still printed, so the reader sees what was measured.
        self.assertEqual(row(out, "frame_time_p95_s")[0][1:6], ["-", "-", "5.00 ms", "-", "-"])

    def test_a_size_that_differs_from_the_budgets_exits_3(self):
        sized_only = {"budgets": [BUDGETS["budgets"][0]]}  # frame_time_p95_s at 1920x1080
        for size in ([320, 180], [1920, 1081]):
            with self.subTest(size=size):
                code, out = self.run(dict(copy.deepcopy(RESULT), size=size), sized_only)
                self.assertEqual(code, 3, out)
                self.assert_nothing_checked(out)
        code, out = self.run(RESULT, sized_only)
        self.assertEqual(code, 0, out)
        self.assertIn("pass", row(out, "frame_time_p95_s")[0][5])

    def test_a_machine_that_no_budget_names_exits_3(self):
        sized_only = {"budgets": [BUDGETS["budgets"][0]]}  # on radeon-780m only
        code, out = self.run(dict(copy.deepcopy(RESULT), machine="iris-xe"), sized_only)
        self.assertEqual(code, 3, out)

    def test_an_empty_list_of_budgets_exits_3(self):
        code, out = self.run(RESULT, {"budgets": []})
        self.assertEqual(code, 3, out)

    def test_a_budget_for_a_metric_the_run_did_not_measure_checks_nothing(self):
        # Only the lux budget applies, and lux comes from a run of its own.
        lux_only = {"budgets": [BUDGETS["budgets"][2]]}
        code, out = self.run(RESULT, lux_only)
        self.assertEqual(code, 3, out)
        self.assertEqual(row(out, "lux_refresh_time_s")[0][5], "not measured")

    def test_a_first_run_with_no_baseline_file_and_no_budget_exits_3(self):
        raytraced = dict(copy.deepcopy(RESULT), tier="raytraced")
        missing = self.run.dir / "radeon-780m" / "empty-room-raytraced.json"
        code, out = self.run(raytraced, baseline_path=missing)
        self.assertEqual(code, 3, out)
        self.assert_nothing_checked(out)

    def test_a_baseline_without_a_budget_compares_with_the_baseline_as_before(self):
        raytraced = dict(copy.deepcopy(RESULT), tier="raytraced")
        code, out = self.run(raytraced, baseline=raytraced)
        self.assertEqual(code, 0, out)
        self.assertEqual(row(out, "frame_time_p95_s")[0][1:6],
                         ["-", "5.00 ms", "5.00 ms", "+0.0%", "pass"])
        self.assertIn("pass:", out)
        slower = with_metrics(raytraced, frame_time_p95_s=0.0061)
        code, out = self.run(slower, baseline=raytraced)
        self.assertEqual(code, 1, out)

    def test_a_baseline_that_shares_no_metric_with_the_run_checks_nothing(self):
        raytraced = dict(copy.deepcopy(RESULT), tier="raytraced")
        other = dict(copy.deepcopy(raytraced), metrics={"still_4k_time_s": 100.0})
        code, out = self.run(raytraced, baseline=other)
        self.assertEqual(code, 3, out)


class NoiseFloor(unittest.TestCase):
    """A regression must be more than 10% worse and also worse by more than a floor.

    The floors come from M1-28's nine runs of one build: a 1 ms frame's p95 and p99 moved by
    0.1 to 0.4 ms between runs, 22% and 39%."""

    def setUp(self):
        self.run = Run(self)

    def test_the_floors_are_the_issues_figures(self):
        self.assertEqual(perf.TIME_FLOOR_S, 0.25e-3)
        self.assertEqual(perf.TIME_FLOOR_SHARE, 0.025)
        self.assertEqual(perf.MEMORY_FLOOR_BYTES, 16 * 2**20)
        self.assertEqual(perf.floor("frame_time_p95_s", 0.001), 0.25e-3)
        self.assertEqual(perf.floor("frame_time_p50_s", 0.001), 0.25e-3)
        # Above 10 ms the floor is 2.5% of the value (both rules agree at 10 ms).
        self.assertAlmostEqual(perf.floor("frame_time_p95_s", 0.010), 0.25e-3)
        self.assertAlmostEqual(perf.floor("still_1080p_time_s", 40.0), 1.0)
        self.assertEqual(perf.floor("gpu_memory_bytes", 4e9), 16 * 2**20)
        self.assertEqual(perf.floor("process_memory_bytes", 0), 16 * 2**20)

    def test_the_noisier_metrics_have_floors_of_their_own(self):
        self.assertEqual(perf.TAIL_FLOOR_S, 0.5e-3)
        self.assertEqual(perf.LOAD_FLOOR_S, 12e-3)
        for name in ("frame_time_p99_s", "gpu_time_p99_s"):
            self.assertEqual(perf.floor(name, 0.0), 0.5e-3, name)
            self.assertEqual(perf.floor(name, 0.001), 0.5e-3, name)
            # The 2.5% share takes over above 20 ms.
            self.assertEqual(perf.floor(name, 0.016), 0.5e-3, name)
            self.assertAlmostEqual(perf.floor(name, 0.040), 1.0e-3, msg=name)
        self.assertEqual(perf.floor("load_time_s", 0.0), 12e-3)
        self.assertEqual(perf.floor("load_time_s", 0.019), 12e-3)
        self.assertAlmostEqual(perf.floor("load_time_s", 3.0), 75e-3)  # 2.5% of a 3 s load
        # Every other time keeps the floor of the issue, the p50s and p95s above all.
        own = {"frame_time_p99_s", "gpu_time_p99_s", "load_time_s"}
        self.assertEqual(set(perf.TIME_FLOORS_S), own)
        for name, unit in perf.METRICS.items():
            if unit == "s" and name not in own:
                self.assertEqual(perf.floor(name, 0.001), perf.TIME_FLOOR_S, name)

    def test_10_percent_worse_but_0_1_ms_passes_and_says_why(self):
        before = with_metrics(RESULT, frame_time_p95_s=0.0009)
        now = with_metrics(RESULT, frame_time_p95_s=0.0010)  # +11.1%, 0.1 ms
        code, out = self.run(now, baseline=before)
        self.assertEqual(code, 0, out)
        cells = row(out, "frame_time_p95_s")[0]
        self.assertEqual(cells[4], "+11.1%")
        self.assertNotIn("FAIL", cells[5])
        self.assertIn("within the 0.25 ms floor", cells[5])

    def test_0_5_ms_worse_on_1_ms_fails_and_names_both_rules(self):
        before = with_metrics(RESULT, frame_time_p95_s=0.0010)
        now = with_metrics(RESULT, frame_time_p95_s=0.0015)
        code, out = self.run(now, baseline=before)
        self.assertEqual(code, 1, out)
        verdict = row(out, "frame_time_p95_s")[0][5]
        self.assertIn("FAIL: more than 10% and 0.25 ms worse than the baseline", verdict)
        self.assertIn("frame_time_p95_s 1.50 ms against 1.00 ms in the baseline", out)

    def test_a_big_change_in_percent_but_under_the_floor_in_time_passes(self):
        # Two of M1-28's pairs: 0.916 to 1.116 ms is +22% but 0.2 ms, under the floor; 0.988 to
        # 1.375 ms is +39% and 0.39 ms, over it (a real change, whatever the noise).
        code, out = self.run(with_metrics(RESULT, frame_time_p95_s=0.001116),
                             baseline=with_metrics(RESULT, frame_time_p95_s=0.000916))
        self.assertEqual(code, 0, out)
        code, out = self.run(with_metrics(RESULT, frame_time_p95_s=0.001375),
                             baseline=with_metrics(RESULT, frame_time_p95_s=0.000988))
        self.assertEqual(code, 1, out)

    def test_over_the_floor_but_within_10_percent_passes(self):
        # 0.5 ms worse on 8 ms is +6.25%: the 10% rule is the one that holds.
        code, out = self.run(with_metrics(RESULT, frame_time_p95_s=0.0075),
                             baseline=with_metrics(RESULT, frame_time_p95_s=0.0070))
        self.assertEqual(code, 0, out)
        self.assertNotIn("floor", row(out, "frame_time_p95_s")[0][5])

    def test_seconds_over_10_ms_use_the_percentage_rule(self):
        before = with_metrics(RESULT, load_time_s=0.5)
        code, out = self.run(with_metrics(RESULT, load_time_s=0.54), baseline=before)
        self.assertEqual(code, 0, out)
        code, out = self.run(with_metrics(RESULT, load_time_s=0.56), baseline=before)
        self.assertEqual(code, 1, out)
        self.assertIn("more than 10% and 12.50 ms worse than the baseline",
                      row(out, "load_time_s")[0][5])

    def test_memory_needs_16_mib_as_well(self):
        before = with_metrics(RESULT, gpu_memory_bytes=100e6)
        code, out = self.run(with_metrics(RESULT, gpu_memory_bytes=112e6), baseline=before)
        self.assertEqual(code, 0, out)  # +12%, but 12 MB is under 16 MiB (16.8 MB)
        self.assertIn("within the 16 MiB floor", row(out, "gpu_memory_bytes")[0][5])
        code, out = self.run(with_metrics(RESULT, gpu_memory_bytes=120e6), baseline=before)
        self.assertEqual(code, 1, out)  # +20%, 20 MB
        self.assertIn("FAIL: more than 10% and 16 MiB worse than the baseline",
                      row(out, "gpu_memory_bytes")[0][5])

    def test_the_p99s_need_0_5_ms(self):
        # Just over the floor fails, just under passes; both are 49% or 51% on a 1 ms tail, so
        # the 10% rule is not the one deciding. p95 keeps its 0.25 ms: see the last check.
        for name in ("frame_time_p99_s", "gpu_time_p99_s"):
            with self.subTest(name=name):
                before = with_metrics(RESULT, **{name: 0.001})
                code, out = self.run(with_metrics(RESULT, **{name: 0.00149}), baseline=before)
                self.assertEqual(code, 0, out)
                cells = row(out, name)[0]
                self.assertEqual(cells[4], "+49.0%")
                self.assertIn("within the 0.50 ms floor", cells[5])
                code, out = self.run(with_metrics(RESULT, **{name: 0.00151}), baseline=before)
                self.assertEqual(code, 1, out)
                self.assertIn("FAIL: more than 10% and 0.50 ms worse than the baseline",
                              row(out, name)[0][5])
        before = with_metrics(RESULT, frame_time_p95_s=0.001)
        code, out = self.run(with_metrics(RESULT, frame_time_p95_s=0.00124), baseline=before)
        self.assertEqual(code, 0, out)
        code, out = self.run(with_metrics(RESULT, frame_time_p95_s=0.00126), baseline=before)
        self.assertEqual(code, 1, out)

    def test_load_time_needs_12_ms(self):
        before = with_metrics(RESULT, load_time_s=0.015)
        code, out = self.run(with_metrics(RESULT, load_time_s=0.02699), baseline=before)
        self.assertEqual(code, 0, out)  # +80%, but 11.99 ms
        cells = row(out, "load_time_s")[0]
        self.assertEqual(cells[4], "+79.9%")
        self.assertIn("within the 12.00 ms floor", cells[5])
        code, out = self.run(with_metrics(RESULT, load_time_s=0.02701), baseline=before)
        self.assertEqual(code, 1, out)
        self.assertIn("FAIL: more than 10% and 12.00 ms worse than the baseline",
                      row(out, "load_time_s")[0][5])

    def test_a_heavy_scene_is_still_judged_by_the_percentage(self):
        # 16 ms p99 and a 3 s load: 10% (1.6 ms, 300 ms) is far above both floors, so the new
        # figures change nothing there.
        before = with_metrics(RESULT, frame_time_p99_s=0.016, load_time_s=3.0)
        code, out = self.run(with_metrics(RESULT, frame_time_p99_s=0.0175, load_time_s=3.29),
                             baseline=before)
        self.assertEqual(code, 0, out)  # +9.4% and +9.7%
        code, out = self.run(with_metrics(RESULT, frame_time_p99_s=0.0177, load_time_s=3.0),
                             baseline=before)
        self.assertEqual(code, 1, out)  # +10.6%, 1.7 ms
        code, out = self.run(with_metrics(RESULT, frame_time_p99_s=0.016, load_time_s=3.31),
                             baseline=before)
        self.assertEqual(code, 1, out)  # +10.3%, 310 ms

    # M1-28's nine runs of empty-room on the Radeon 780M (git 973789c eight times, fd3e83c
    # once), in milliseconds: frame_time_p99_s, gpu_time_p99_s, load_time_s. One build, so no
    # run is a regression of another.
    M1_28 = [(0.988, 0.890, 18.925), (1.375, 1.224, 19.163), (1.352, 1.254, 15.581),
             (1.086, 1.038, 10.873), (1.026, 0.999, 16.909), (1.000, 0.901, 13.295),
             (1.073, 1.009, 10.359), (1.027, 0.912, 19.354), (1.279, 1.129, 18.288)]
    M1_28_METRICS = ("frame_time_p99_s", "gpu_time_p99_s", "load_time_s")

    def test_no_two_runs_of_the_same_build_fail_on_the_p99s_or_the_load_time(self):
        pairs = [(a, b) for a in self.M1_28 for b in self.M1_28 if a is not b]
        self.assertEqual(len(pairs), 72)
        for a, b in pairs:
            for name, before, now in zip(self.M1_28_METRICS, a, b):
                reason, _ = perf.against_baseline(name, now * 1e-3, before * 1e-3)
                self.assertIsNone(reason, f"{name}: {before} to {now} ms")

    def test_the_floor_of_the_p95_failed_those_runs(self):
        # Why the floors differ: with 10% and 0.25 ms (2.5% of the baseline above 10 ms) these
        # same 72 ordered pairs fail 16 times on frame_time_p99_s, 7 on gpu_time_p99_s and 27
        # on load_time_s.
        def failing(index):
            return sum(1 for a in self.M1_28 for b in self.M1_28 if a is not b
                       and b[index] > a[index] * 1.1
                       and b[index] - a[index] > max(0.25, 0.025 * a[index]))

        self.assertEqual([failing(i) for i in range(3)], [16, 7, 27])

    def test_a_budget_still_fails_whatever_the_floor_says(self):
        code, out = self.run(with_metrics(RESULT, frame_time_p95_s=0.0081),
                             baseline=with_metrics(RESULT, frame_time_p95_s=0.0080))
        self.assertEqual(code, 1, out)
        self.assertIn("over budget", row(out, "frame_time_p95_s")[0][5])

    def test_an_improvement_is_never_a_regression(self):
        code, out = self.run(with_metrics(RESULT, frame_time_p95_s=0.0001),
                             baseline=with_metrics(RESULT, frame_time_p95_s=0.0020))
        self.assertEqual(code, 0, out)
        self.assertEqual(row(out, "frame_time_p95_s")[0][5], "pass")

    def test_a_zero_baseline_is_compared_by_the_floor_alone(self):
        # Time: 0.25 ms. A percentage of 0 is undefined, so the change column says "new".
        before = with_metrics(RESULT, gpu_time_p95_s=0)
        code, out = self.run(with_metrics(RESULT, gpu_time_p95_s=0.0001), baseline=before)
        self.assertEqual(code, 0, out)
        cells = row(out, "gpu_time_p95_s")[0]
        self.assertEqual(cells[2:5], ["0.00 ms", "0.10 ms", "new"])
        self.assertIn("within the 0.25 ms floor", cells[5])
        code, out = self.run(with_metrics(RESULT, gpu_time_p95_s=0.0003), baseline=before)
        self.assertEqual(code, 1, out)
        cells = row(out, "gpu_time_p95_s")[0]
        self.assertEqual(cells[4], "new")
        self.assertIn("FAIL: more than 0.25 ms above the baseline of 0", cells[5])
        # Memory: 16 MiB.
        before = with_metrics(RESULT, gpu_memory_bytes=0)
        code, out = self.run(with_metrics(RESULT, gpu_memory_bytes=10e6), baseline=before)
        self.assertEqual(code, 0, out)
        self.assertEqual(row(out, "gpu_memory_bytes")[0][4], "new")
        code, out = self.run(with_metrics(RESULT, gpu_memory_bytes=20e6), baseline=before)
        self.assertEqual(code, 1, out)

    def test_zero_against_zero_is_no_change(self):
        zero = with_metrics(RESULT, gpu_time_p95_s=0)
        code, out = self.run(zero, baseline=zero)
        self.assertEqual(code, 0, out)
        cells = row(out, "gpu_time_p95_s")[0]
        self.assertEqual(cells[4:6], ["+0.0%", "pass"])


class BadInput(unittest.TestCase):
    def setUp(self):
        self.run = Run(self)

    def assert_rejected(self, expected, **kwargs):
        code, out = self.run(**kwargs)
        self.assertEqual(code, 2, out)
        self.assertIn(expected, out)

    def test_an_unknown_metric_is_rejected(self):
        self.assert_rejected("frame_time_95_s", result=with_metrics(RESULT, frame_time_95_s=0.1))

    def test_a_value_that_is_not_a_finite_number_is_rejected(self):
        for value in ("5", True, -1, None):
            with self.subTest(value=value):
                self.assert_rejected("frame_time_p95_s",
                                     result=with_metrics(RESULT, frame_time_p95_s=value))
        nan = json.dumps(RESULT).replace("0.005", "NaN")
        self.assert_rejected("NaN", result=nan)

    def test_another_schema_or_not_json_is_rejected(self):
        for schema in (2, True, 1.0, "1"):
            with self.subTest(schema=schema):
                self.assert_rejected("schema", result=dict(RESULT, schema=schema))
        self.assert_rejected("result.json", result="{ not json")
        self.assert_rejected("scene", result={k: v for k, v in RESULT.items() if k != "scene"})

    def test_json_nested_too_deep_is_rejected_not_a_crash(self):
        self.assert_rejected("result.json", result="[" * 200000)

    def test_an_unknown_tier_or_a_git_revision_that_is_not_a_slug_is_rejected(self):
        self.assert_rejected("tier", result=dict(RESULT, tier="std"))
        self.assert_rejected("git_revision", result=dict(RESULT, git_revision="x\n# FAIL\n|a|"))
        self.assert_rejected("git_revision", baseline=dict(RESULT, git_revision="a" * 65))

    def test_a_baseline_for_other_conditions_is_rejected(self):
        for key, value in (("scene", "gallery-50"), ("tier", "raytraced"),
                           ("machine", "iris-xe"), ("size", [1280, 720])):
            with self.subTest(key=key):
                self.assert_rejected(key, baseline=dict(RESULT, **{key: value}))

    def test_a_malformed_budget_is_rejected(self):
        for change, expected in (({"unit": "ms"}, "unit"), ({"metric": "fps"}, "fps"),
                                 ({"enforced_from": "M1.5"}, "enforced_from"),
                                 ({"tier": "ultra"}, "tier"), ({"hardware": []}, "hardware"),
                                 ({"limit": -1}, "limit")):
            with self.subTest(change=change):
                budgets = copy.deepcopy(BUDGETS)
                budgets["budgets"][0].update(change)
                self.assert_rejected(expected, budgets=budgets)

    def test_a_file_too_large_is_rejected(self):
        big = dict(RESULT, padding="x" * (perf.MAX_FILE_BYTES + 1))
        self.assert_rejected("result.json", result=big)

    def test_a_malformed_milestone_is_rejected(self):
        with self.assertRaises(SystemExit) as caught:
            self.run(milestone="1")
        self.assertEqual(caught.exception.code, 2)


class RepositoryBudgets(unittest.TestCase):
    """bench/budgets.json against docs/product/blueprint.md, section 6, written out by hand."""

    # metric, scene, tier, hardware, limit, enforced_from
    EXPECTED = {
        ("frame_time_p95_s", "gallery-50", "standard", ("radeon-780m",), 0.0167, "M4"),
        ("frame_time_p95_s", "gallery-50", "standard", ("iris-xe",), 0.033, "M4"),
        ("frame_time_p95_s", "gallery-50", "raytraced", ("rtx-2060",), 0.0167, "M5"),
        ("frame_time_p95_s", "empty-room", "standard", ("radeon-780m",), 0.008, "M1"),
        ("frame_time_p95_s", "empty-room", "raytraced", ("rtx-2060",), 0.008, "M5"),
        ("gpu_memory_bytes", "gallery-50", "standard", ("any",), 1.5e9, "M2"),
        ("gpu_memory_bytes", "gallery-50", "raytraced", ("any",), 3e9, "M5"),
        ("process_memory_bytes", "gallery-50", "standard", ("any",), 2e9, "M2"),
        ("process_memory_bytes", "gallery-50", "raytraced", ("any",), 2.5e9, "M5"),
        ("load_time_s", "gallery-50", "standard", ("radeon-780m", "iris-xe"), 3, "M4"),
        ("load_time_s", "gallery-50", "raytraced", ("rtx-2060",), 3, "M5"),
        ("startup_time_s", "empty-room", "standard", ("radeon-780m", "iris-xe"), 2, "M4"),
        ("startup_time_s", "empty-room", "raytraced", ("rtx-2060",), 2, "M5"),
        ("bake_preview_time_s", "gallery-50", "standard", ("ryzen-7-8840u",), 2, "M3"),
        ("bake_full_time_s", "gallery-50", "standard", ("ryzen-7-8840u",), 30, "M3"),
        ("bake_frame_time_p95_s", "gallery-50", "standard", ("ryzen-7-8840u",), 0.0167, "M3"),
        ("lux_refresh_time_s", "gallery-50", "standard", ("ryzen-7-8840u",), 1, "M2"),
        ("lux_refresh_time_s", "gallery-50", "raytraced", ("rtx-2060",), 1, "M5"),
        ("still_1080p_time_s", "gallery-50", "standard", ("ryzen-7-8840u",), 60, "M3"),
        ("still_1080p_time_s", "gallery-50", "raytraced", ("rtx-2060",), 10, "M5"),
        ("still_4k_time_s", "gallery-50", "standard", ("ryzen-7-8840u",), 900, "M3"),
        ("still_4k_time_s", "gallery-50", "raytraced", ("rtx-2060",), 120, "M5"),
    }

    def setUp(self):
        path = ROOT / "bench" / "budgets.json"
        self.budgets = perf.check_budgets(perf.load_json(path), path)

    def test_every_budget_of_the_blueprint_is_there_once(self):
        found = [(b["metric"], b["scene"], b["tier"], tuple(b["hardware"]), b["limit"],
                  b["enforced_from"]) for b in self.budgets]
        self.assertEqual(len(found), len(set(found)))
        self.assertEqual(set(found), self.EXPECTED)

    def test_every_budget_has_the_fields_the_task_names(self):
        for budget in self.budgets:
            for field in ("metric", "limit", "unit", "scene", "tier", "hardware",
                          "enforced_from"):
                self.assertIn(field, budget)

    def test_frame_time_budgets_are_at_1080p(self):
        for budget in self.budgets:
            if "frame_time" in budget["metric"]:
                self.assertEqual(budget.get("size"), [1920, 1080], budget)


class CommandLine(unittest.TestCase):
    def test_help_documents_the_result_schema(self):
        done = subprocess.run([sys.executable, str(SCRIPT), "--help"], capture_output=True,
                              text=True, check=False)
        self.assertEqual(done.returncode, 0, done.stderr)
        for word in ("--budgets", "--baseline", "--milestone", '"schema": 1', '"metrics"',
                     *perf.METRICS):
            self.assertIn(word, done.stdout)

    def test_help_names_every_exit_code(self):
        done = subprocess.run([sys.executable, str(SCRIPT), "--help"], capture_output=True,
                              text=True, check=False)
        for code in ("Exits 1", "Exits 2", "Exits 3", "nothing was checked"):
            self.assertIn(code, done.stdout)

    def test_both_python_files_carry_the_spdx_line(self):
        line = "# SPDX-License-Identifier: Apache-2.0"
        script = SCRIPT.read_text(encoding="utf-8").splitlines()
        self.assertEqual(script[0], "#!/usr/bin/env python3")
        self.assertEqual(script[1], line)  # after the shebang
        self.assertEqual(Path(__file__).read_text(encoding="utf-8").splitlines()[0], line)


if __name__ == "__main__":
    unittest.main()
