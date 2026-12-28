#!/usr/bin/env python3
"""橋渡しのテスト。SDK の musegadget.muse_turn が要る（なければ飛ばす）。

    MUSEGADGET_SRC=<muse-gadget-sdk>/linux/src python3 software/apps/muse/tests/bridge_test.py
"""
import asyncio
import unittest

from fake_muse import ANSWER, FakeMuse, event

try:
    import muse_bridge
except ImportError as exc:
    if (exc.name or "").split(".")[0] != "musegadget":
        raise
    raise SystemExit("bridge: skipped (set MUSEGADGET_SRC)")


class BridgeTest(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        muse_bridge.RETRY_S = (0.05,)
        self.fake = FakeMuse()
        await self.fake.start()
        self.out, self.lines = [], asyncio.Queue()
        self.bridge = muse_bridge.Bridge(self.fake.connect, lambda *f: self.out.append(f))
        self.task = asyncio.ensure_future(self.bridge.run(self.lines))
        await self.until("online")

    async def asyncTearDown(self):
        self.lines.put_nowait(None)
        await asyncio.wait_for(self.task, 5)
        self.fake.drop()
        self.fake.server.close()

    async def until(self, kind, count=1, timeout=8):
        async def wait():
            while sum(f[0] == kind for f in self.out) < count:
                await asyncio.sleep(0.02)
        await asyncio.wait_for(wait(), timeout)

    def text(self):
        out = ""
        for f in self.out:
            if f[0] == "clear":
                out = ""
            elif f[0] == "block":
                out += "|"
            elif f[0] == "text":
                out += f[1]
        return out

    def kinds(self):
        return [f[0] for f in self.out]

    async def test_answer(self):
        self.lines.put_nowait("send\t一行目\\n二行目\\\\\n")
        await self.until("end")
        self.assertEqual(self.fake.received, ["一行目\n二行目\\"])
        self.assertEqual(self.text(), ANSWER)
        self.assertEqual(self.out[-1], ("end", "done", ""))
        self.assertIn(("status", "考えています"), self.out)
        self.assertNotIn("incoming", self.kinds())      # 自分の文は、こだまとして出さない
        # 終わったあとに同じ答えの行がまた届いても、新しい点にしない
        n = len(self.out)
        self.fake.push(event("message.assistant", message_id="assistant-msg-reply-user-1", display_text=ANSWER))
        await asyncio.sleep(0.3)
        self.assertEqual(len(self.out), n)

    async def test_two_messages_and_correction(self):
        async def script(user, text):
            await self.fake.reply("a", user, "調べます。")
            await self.fake.reply("b", user, "分かりました。", step=3)
            self.fake.push(event("message.assistant", message_id="assistant-msg-a", reply_to_message_id=user,
                                 display_text="調べました。"))
            self.fake.push(event("task.status", reply_to_message_id=user, task_id="t", status="completed"))
        self.fake.script = script
        self.lines.put_nowait("send\tx")
        await self.until("end")
        self.assertEqual(self.text(), "調べました。|分かりました。")
        self.assertEqual(self.kinds().count("clear"), 1)

    async def test_incoming(self):
        await self.fake.reply("hello", None, "会議の 10 分前です。")
        await self.until("end")
        self.assertEqual(self.out[1], ("incoming", ""))
        self.assertEqual(self.text(), "会議の 10 分前です。")
        self.fake.push(event("message.user", message_id="phone-1", role="user", display_text="スマホから"))
        await self.fake.reply("r", "phone-1", "はい。")
        await self.until("end", 2)
        self.assertIn(("incoming", "スマホから"), self.out)

    async def test_stop(self):
        gate = asyncio.Event()

        async def script(user, text):
            await self.fake.reply("a" + user, user, "途中")
            await gate.wait()
            await self.fake.reply("b" + user, user, "続き")
            self.fake.push(event("task.status", reply_to_message_id=user, task_id="t", status="completed"))
        self.fake.script = script
        self.lines.put_nowait("send\tx")
        await self.until("text")
        await asyncio.sleep(0.1)
        self.lines.put_nowait("stop")
        await asyncio.sleep(0.1)
        n = len(self.out)
        gate.set()
        await asyncio.sleep(0.5)
        self.assertEqual(len(self.out), n)              # やめたあとの答えは出さない
        self.assertIsNone(self.bridge.turn)
        self.fake.script = self.fake.answer
        self.lines.put_nowait("send\ty")
        await self.until("end")
        self.assertTrue(self.text().endswith(ANSWER))

    async def test_refused(self):
        self.fake.refuse = "not connected to the Muse"
        self.lines.put_nowait("send\tx")
        await self.until("end")
        self.assertEqual(self.out[-1][1], "failed")
        self.assertIn("not connected", self.out[-1][2])

    async def test_reconnect(self):
        async def script(user, text):
            self.fake.push(event("agent.status", reply_to_message_id=user, activity_code="working"))
        self.fake.script = script
        self.lines.put_nowait("send\tx")
        await self.until("status")
        self.fake.drop()
        await self.until("online", 2)
        self.assertIn("offline", self.kinds())
        self.assertEqual([f[1] for f in self.out if f[0] == "end"], ["failed"])
        self.assertEqual(self.fake.received, ["x"])     # 送り直さない


if __name__ == "__main__":
    unittest.main()
