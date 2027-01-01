"""Linux supervisor policy, independent of a cooked server."""
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "Tools/FractalVerse"))
from region_pool import Pool, tick, publish


class Policy(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.pool = Pool(None, None, self.root, "test", capacity=1, grace=5)
        self.addCleanup(self.pool.close)
        self.universe = Mock()
        self.universe.leased.return_value = False
        self.worker = Mock(port=17900, instance="pilot", world=self.root, retiring=None, idle=None)
        self.worker.proc.poll.return_value = None
        self.worker.heartbeat.return_value = {"connectedClients": 1}
        self.pool.launch = Mock(return_value=self.worker)

    def step(self, at, *names):
        publish(self.root / "demand.json", dict(worldId="test", regions=names))
        with patch("region_pool.time.monotonic", return_value=at):
            return tick(self.pool, self.universe)

    def test_idle(self):
        self.assertEqual(self.step(0,"Janek","Jarnell"), {})
        self.assertEqual(list(self.step(1,"Janek","Jarnell")), ["Janek"])
        self.pool.launch.assert_called_once()
        self.step(2)
        self.step(50)
        self.assertIsNone(self.worker.idle)
        self.worker.heartbeat.return_value["connectedClients"] = 0
        self.step(51)
        self.universe.leased.side_effect = TimeoutError()
        self.step(60)
        self.assertIsNone(self.worker.idle)
        self.universe.leased.side_effect = None
        self.step(61)
        self.step(65,"Janek")
        self.step(66)
        self.assertFalse((self.root / "retire.request").exists())
        self.step(71)
        self.assertEqual((self.root / "retire.request").read_text(),"pilot")

    def test_exclusive(self):
        with self.assertRaises(BlockingIOError):
            Pool(None,None,self.root,"test")
        with self.assertRaises(ValueError):
            self.step(1,"Janek","janek")

    def test_isolation(self):
        with self.assertRaises(ValueError):
            self.step(1,"../bad")
        publish(self.root / "demand.json",dict(worldId="other",regions=["Janek"]))
        with self.assertRaises(ValueError):
            tick(self.pool,self.universe)
        self.universe.leased.side_effect = TimeoutError()
        self.assertFalse(self.step(2,"Janek"))
        self.pool.launch.assert_not_called()


if __name__ == "__main__":
    unittest.main()
