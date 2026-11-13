#!/usr/bin/env python3
"""Host-only staging arithmetic/interleaving models tied to the driver source.

No devices, generated tree, or kernel outputs are opened. These models do not
claim hardware or kernel scheduler validation. Run with Python 3.10 or newer.
"""
from pathlib import Path
import re
import unittest

SOURCE = Path(__file__).with_name("pudding_ufs.c.txt").read_text(encoding="utf-8")
BLOCK = int(re.search(r"#define PUDDING_UFS_BLOCK\s+(\d+)ULL", SOURCE)[1])
_data_factors = re.search(r"#define DATA_BYTES\s+\((\d+) \* (\d+)\)", SOURCE)
DATA = int(_data_factors[1]) * int(_data_factors[2])
STRATEGY = SOURCE.split("pudding_ufs_strategy(struct buf *bp)", 1)[1].split("static int\npudding_ufs_ioctl", 1)[0]


def chunks(start, length):
    done = 0
    while done < length:
        offset = start + done
        remainder = offset % BLOCK
        count = min(length - done, DATA - remainder)
        blocks = (remainder + count + BLOCK - 1) // BLOCK
        yield offset // BLOCK, remainder, count, blocks
        done += count


def schedules(locked, failing_reader=None):
    """Enumerate two readers with fragmented command reads and a final copy.

    Each read event models a command-locked DMA-to-bounce copy. Command locking
    alone permits another reader between those events. A separate staging lock
    owns both fragments and the destination copy, including the failure exit.
    """
    completed = corrupt = 0
    stack = [((0, 0), None, (None, None), (None, None))]
    seen = set()
    while stack:
        pcs, owner, bounce, outputs = stack.pop()
        state = (pcs, owner, bounce, outputs)
        if state in seen:
            continue
        seen.add(state)
        if pcs == (5, 5):
            completed += 1
            corrupt += any(outputs[i] != (i, i) for i in range(2) if i != failing_reader)
            if failing_reader is not None:
                assert outputs[failing_reader] is None
            assert owner is None
            continue
        advanced = False
        for who, pc in enumerate(pcs):
            if pc == 5 or (pc == 0 and locked and owner is not None):
                continue
            advanced = True
            next_pc = list(pcs)
            next_bounce = list(bounce)
            next_outputs = list(outputs)
            next_owner = owner
            if pc == 0 and locked:
                next_owner = who
            elif pc in (1, 2):
                if locked:
                    assert owner == who
                next_bounce[pc - 1] = who
            elif pc == 3 and who != failing_reader:
                if locked:
                    assert owner == who
                next_outputs[who] = tuple(bounce)
            elif pc == 4 and locked:
                assert owner == who
                next_owner = None
            next_pc[who] += 1
            stack.append((tuple(next_pc), next_owner, tuple(next_bounce), tuple(next_outputs)))
        assert advanced, "model deadlock"
    return completed, corrupt


class StagingTests(unittest.TestCase):
    def test_source_matches_bounds_and_ownership_model(self):
        self.assertEqual(DATA % BLOCK, 0)
        for text in (
            "uint32_t in_block = (uint32_t)(chunk_off % PUDDING_UFS_BLOCK);",
            "if (chunk > DATA_BYTES - in_block)",
            "chunk = DATA_BYTES - in_block;",
            "chunk_blocks = (uint32_t)((in_block + chunk +",
            "PUDDING_UFS_BLOCK - 1) / PUDDING_UFS_BLOCK);",
            "if (!pudding_ufs.ready || pudding_ufs.bounce == NULL)",
        ):
            self.assertIn(text, STRATEGY)
        lock = STRATEGY.index("lck_mtx_lock(&pudding_ufs_bounce_lock);")
        read = STRATEGY.index("error = ufs_read_file_blocks(")
        copy = STRATEGY.index("bcopy(pudding_ufs.bounce + in_block")
        unlock = STRATEGY.index("lck_mtx_unlock(&pudding_ufs_bounce_lock);")
        error_exit = STRATEGY.index("if (error) {", unlock)
        self.assertLess(lock, read)
        self.assertLess(read, copy)
        self.assertLess(copy, unlock)
        self.assertLess(unlock, error_exit)
        self.assertIn("if (error == 0) {", STRATEGY[read:copy])
        self.assertNotRegex(STRATEGY[lock:unlock], r"\b(?:goto|return)\b")
        self.assertEqual(STRATEGY.count("lck_mtx_lock(&pudding_ufs_bounce_lock)"), 1)
        self.assertEqual(STRATEGY.count("lck_mtx_unlock(&pudding_ufs_bounce_lock)"), 1)
        self.assertIn("static LCK_MTX_DECLARE(pudding_ufs_bounce_lock, &pudding_ufs_lock_grp);", SOURCE)

    def test_all_remainders_and_boundary_lengths(self):
        tested = 0
        for remainder in range(BLOCK):
            for length in (0, 1, 511, 512, BLOCK - 1, BLOCK, DATA - remainder,
                           DATA - remainder + 1, DATA, DATA + 1, DATA * 3 + 511):
                total = 0
                for block, skip, count, blocks in chunks(remainder, length):
                    self.assertGreater(count, 0)
                    self.assertLessEqual(blocks * BLOCK, DATA)
                    self.assertLessEqual(skip + count, blocks * BLOCK)
                    self.assertEqual(block * BLOCK + skip, remainder + total)
                    total += count
                self.assertEqual(total, length)
                tested += 1
        self.assertEqual(tested, 45056)

    def test_original_os_slice_and_negative_control(self):
        start = 34 * 512
        parts = list(chunks(start, DATA))
        self.assertEqual(start % BLOCK, 1024)
        self.assertEqual(parts, [(4, 1024, DATA - 1024, 32), (36, 0, 1024, 1)])
        old_blocks = ((start % BLOCK) + DATA + BLOCK - 1) // BLOCK
        self.assertEqual(old_blocks, 33)
        self.assertGreater(old_blocks * BLOCK, DATA)

    def test_copy_matches_original_bytes_across_chunks(self):
        media = bytes((i * 17 + i // BLOCK) % 251 for i in range(DATA * 5))
        for start in (0, 1, 512, 34 * 512, BLOCK - 1):
            for length in (0, 1, BLOCK, DATA, DATA + 1, DATA * 3):
                output = bytearray()
                for block, skip, count, blocks in chunks(start, length):
                    staging = media[block * BLOCK:(block + blocks) * BLOCK]
                    self.assertEqual(len(staging), blocks * BLOCK)
                    output.extend(staging[skip:skip + count])
                self.assertEqual(output, media[start:start + length])

    def test_interleavings_and_read_failure(self):
        completed, corrupt = schedules(False)
        self.assertGreater(completed, 0)
        self.assertGreater(corrupt, 0, "negative control must expose the old race")
        for failure in (None, 0, 1):
            completed, corrupt = schedules(True, failure)
            self.assertGreater(completed, 0)
            self.assertEqual(corrupt, 0)

    def test_probe_and_logger_have_separate_lifetimes(self):
        probe = SOURCE.split("pudding_ufs_probe(void)", 1)[1].split("/*\n * PUDDING:", 1)[0]
        ready = probe.index("pudding_ufs.ready = TRUE;")
        self.assertNotIn("pudding_ufs.bounce", probe[ready:])
        rootdev = SOURCE.split("pudding_ufs_rootdev(dev_t *dev)\n{", 1)[1]
        self.assertLess(rootdev.index("lck_mtx_lock(&pudding_ufs_lock)"), rootdev.index("pudding_ufs_probe()"))
        logger = SOURCE.split("/* Persistent kernel log", 1)[1].split("/* ---- block device entry points", 1)[0]
        self.assertNotIn("pudding_ufs.bounce", logger)
        self.assertNotIn("pudding_ufs_bounce_lock", logger)
        self.assertIn("lck_mtx_try_lock(&pudding_ufs_cmd_lock)", logger)
        adopt = SOURCE.split("pudding_ufs_adopt(void)", 1)[1].split("/* ---- probe and registration", 1)[0]
        self.assertIn("VM_KERN_MEMORY_BSD) != KERN_SUCCESS || bounce_va == 0", adopt)
        self.assertIn('pudding_fbcon_mark("ufs: no bounce buffer\\n");\n\t\treturn ENOMEM;', adopt)


if __name__ == "__main__":
    unittest.main(verbosity=2)
