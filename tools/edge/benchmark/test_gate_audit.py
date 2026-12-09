#!/usr/bin/env python3
import tempfile
import unittest
from pathlib import Path

from benchmark import BenchmarkError
from gate_audit import audit, load_progress, open_blockers


class GateAuditTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.issues = Path(self.temp.name)
        for number in (5, 16, 61, 104, 112, 113):
            self.ticket(number, "done" if number == 61 else "claimed")
        (self.issues / "04-performance-integration.md").write_text(
            "Blocked by: 61, 104, 112, 113, 16\n"
            "Deferred-Historical: 104\nDeferred-Optimization: 16\n")
        (self.issues / "06-final.md").write_text("Blocked by: 5, 61, 112\n")

    def tearDown(self):
        self.temp.cleanup()

    def ticket(self, number, progress):
        (self.issues / ("%d-sample.md" % number)).write_text(
            "# ticket\nProgress: %s\n" % progress)

    def test_includes_three_digit_tickets_and_deferred_categories(self):
        self.assertEqual(audit(self.issues), {
            "04-performance-integration.md": [112, 113],
            "06-final.md": [5, 112],
        })

    def test_duplicate_ticket_number_is_rejected(self):
        (self.issues / "100-first.md").write_text("Progress: claimed\n")
        (self.issues / "100-second.md").write_text("Progress: claimed\n")
        with self.assertRaises(BenchmarkError):
            load_progress(self.issues)

    def test_missing_progress_is_rejected(self):
        (self.issues / "112-sample.md").write_text("# no progress field\n")
        with self.assertRaises(BenchmarkError):
            load_progress(self.issues)

    def test_missing_dependency_is_rejected(self):
        (self.issues / "112-sample.md").unlink()
        with self.assertRaises(BenchmarkError):
            open_blockers(self.issues / "06-final.md", load_progress(self.issues))

    def test_open_includes_claimed_and_open(self):
        self.ticket(112, "open")
        self.ticket(113, "done")
        progress = load_progress(self.issues)
        self.assertEqual(open_blockers(
            self.issues / "04-performance-integration.md", progress), [112])


if __name__ == "__main__":
    unittest.main(verbosity=2)
