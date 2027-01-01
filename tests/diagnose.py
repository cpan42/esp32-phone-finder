"""Exercise the diagnostic CLI without hitting the device or sending a notification."""
import io
import sys
import unittest
from contextlib import redirect_stdout
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import diagnose


def snapshot(uptime=200, revision=1):
    phone = dict(id=0, name="private-name", paired=True, pending=False, result=0, age=0)
    return dict(setup=False, learning=-1, phones=[phone], revision=revision,
                uptime=uptime, rssi=-62, rf=-1)


class DiagnosisTest(unittest.TestCase):
    def simulate(self, states, answers):
        output = io.StringIO()
        with patch.object(diagnose, "request", side_effect=states) as request, \
                patch.object(diagnose.getpass, "getpass", return_value="private-password"), \
                patch.object(diagnose.time, "sleep"), patch("builtins.input", side_effect=answers), \
                redirect_stdout(output):
            diagnose.diagnose("192.0.2.1")
        self.assertNotIn("private-name", output.getvalue())
        self.assertNotIn("private-password", output.getvalue())
        return [c.args[2] for c in request.call_args_list if len(c.args) == 3]

    def test_read_only_by_default(self):
        self.assertEqual(self.simulate([snapshot()] * 3, ["", ""]), [])

    def test_explicit_test_sends_once(self):
        posts = self.simulate([snapshot()] * 3 + [None, snapshot()], ["", "y"])
        self.assertEqual(posts, [dict(op="test", id=0, revision=1)])

    def test_abort_if_configuration_changed_or_rebooted(self):
        for changed in (snapshot(revision=2), snapshot(uptime=2)):
            self.assertEqual(self.simulate([snapshot(), snapshot(), changed], ["", "y"]), [])

    def test_multiple_targets_never_trigger_automatic_test(self):
        state = snapshot()
        state["phones"].append(dict(state["phones"][0], id=1))
        self.assertEqual(self.simulate([state] * 3, [""]), [])


if __name__ == "__main__":
    unittest.main()
