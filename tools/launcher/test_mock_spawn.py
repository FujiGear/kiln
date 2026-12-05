"""The in-memory KAP world; no socket or game process."""
import runpy
import unittest
from pathlib import Path

mock = runpy.run_path(str(Path(__file__).with_name("mock-admin.py")))


class MockSpawn(unittest.TestCase):
    def setUp(self):
        self.world = mock["World"]({})
        self.req = dict(guid="00000000-0000-0000-0000-000000000001", x=0, y=0, z=0)

    def test_counted_batches_keep_individual_ids(self):
        w = self.world
        maximum = 2**31 - 1
        self.assertEqual(w.op_spawn(dict(self.req, count=21))["spawned"], 21)
        item = w.op_spawn_item({})["entity"]
        self.assertEqual(w.op_spawn(dict(self.req, count=maximum))["spawned"], maximum)
        self.assertEqual(w.state()["spawned"], maximum + 21)
        with self.assertRaises(mock["AdminError"]):
            w.op_kill(dict(entity=item))
        middle = dict(entity=item + 100)
        self.assertFalse(w.op_health(middle)["dead"])
        self.assertTrue(w.op_kill(middle)["killed"])
        with self.assertRaises(mock["AdminError"]):
            w.op_health(middle)
        self.assertEqual(w.op_despawn_spawned({})["removed"], maximum + 20)
        self.assertEqual(w.state()["spawned"], 0)

    def test_count_is_a_positive_int32_or_defaults_to_one(self):
        for bad in (1.5, 0, 2**31, True, "1"):
            with self.assertRaises(mock["AdminError"]):
                self.world.op_spawn(dict(self.req, count=bad))
        self.assertEqual(self.world.op_spawn(dict(self.req, count=None))["spawned"], 1)


if __name__ == "__main__":
    unittest.main()
