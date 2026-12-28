#!/usr/bin/env python3
"""橋渡しのテスト。SDK の musegadget.muse_turn が要る（なければ飛ばす）。

    MUSEGADGET_SRC=<muse-gadget-sdk>/linux/src python3 software/apps/muse/tests/bridge_test.py
"""
import asyncio
import base64
import io
import json
import os
import tempfile
import unittest
import wave

from fake_muse import ANSWER, PAST, SPOKEN, FakeMuse, event, option, past

try:
    import muse_bridge
    import muse_voice
except ImportError as exc:
    if (exc.name or "").split(".")[0] != "musegadget":
        raise
    raise SystemExit("bridge: skipped (set MUSEGADGET_SRC)")


class BridgeTest(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        muse_bridge.RETRY_S = (0.05,)
        self.fake = FakeMuse()
        self.fake.history = getattr(self, "history", [])
        await self.fake.start()
        self.out, self.lines = [], asyncio.Queue()
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.side_file = os.path.join(folder.name, "state", "side")
        self.bridge = muse_bridge.Bridge(self.fake.connect, lambda *f: self.out.append(f),
                                         self.fake.connect_voice, self.side_file)
        self.task = asyncio.ensure_future(self.bridge.run(self.lines))
        await self.until("online")
        await asyncio.wait_for(self.bridge.past, 5)
        await self.until("past-end")
        self.fake.voice_opened = self.fake.voice_closed = 0
        self.out[:] = self.out if self.id().endswith("test_past") else [("online",)]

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

    async def test_voice(self):
        pcm = bytes(range(256)) * 250
        self.lines.put_nowait("voice-start\n")
        await asyncio.sleep(0.2)
        self.assertEqual(self.fake.voice_opened, 1)     # 話している間に、もうつないである
        for i in range(0, len(pcm), 12000):
            self.lines.put_nowait("voice\t" + base64.b64encode(pcm[i:i + 12000]).decode() + "\n")
        self.lines.put_nowait("voice-end\n")
        await self.until("end")
        with wave.open(io.BytesIO(self.fake.voices[0])) as w:
            self.assertEqual((w.getnchannels(), w.getsampwidth(), w.getframerate()), (1, 2, 16000))
            self.assertEqual(w.readframes(10 ** 9), pcm)
        self.assertEqual([f for f in self.out if f[0] == "request"], [("request", SPOKEN)])
        self.assertNotIn("incoming", self.kinds())
        self.assertEqual(self.text(), ANSWER)
        self.assertEqual(self.out[-1], ("end", "done", ""))
        await asyncio.sleep(0.1)
        self.assertEqual(self.fake.voice_closed, 1)

    async def test_voice_words_after_the_answer(self):
        row = {"message_id": "voice-1", "role": "user"}
        self.fake.push(event("message.user", message_id="p", role="user", display_text="[file:audio/wav workspace/p.wav]"))
        await self.until("incoming-voice")              # スマホで話した分
        self.fake.push(event("message.user", message_id="p", role="user", display_text="もしもし\n[file:audio/wav a]"))
        await self.fake.reply("r", "p", "はい。")
        await self.until("end")
        self.assertIn(("request", "もしもし"), self.out)

        async def send_voice(wav, session_id=None, output_modality=None):
            self.fake.push(event("message.user", display_text="[Voice note]", **row))
            asyncio.ensure_future(self.fake.answer("voice-1", ""))
            return {"ok": True, "status": 200, "response": {"result": {"message_id": "voice-1", "session_id": "main"}}}
        self.fake.send_voice = send_voice
        for line in ("voice-start", "voice\t" + "AAAA" * 100, "voice-end"):
            self.lines.put_nowait(line)
        await self.until("end", 2)
        self.assertEqual(self.kinds().count("request"), 1)      # パスや [Voice note] は出さない
        self.fake.push(event("message.user", display_text="遅れて届いた\n[file:audio/wav workspace/x.wav]", **row))
        await self.until("request", 2)
        self.assertEqual(self.out[-1], ("request", "遅れて届いた"))

    def asks(self):
        """画面に渡した過去の依頼。古い順"""
        return [f[1] for f in self.out if f[0] in ("past", "past-voice")][::-1]

    async def restart_past(self, history):
        self.bridge.past, self.bridge.more = None, True
        self.bridge.step = self.bridge.read_count = 0
        self.fake.asked, self.fake.history = [], history
        self.out.clear()
        self.lines.put_nowait("past\n")

    async def test_past(self):
        self.assertEqual(self.out[-1][0], "past-end")
        await self.restart_past(PAST)
        await self.until("past-end")
        self.assertEqual(self.fake.asked, [("GET", "/chat/history?limit=40")])
        self.assertEqual(self.out[:2], [("past-voice", "傘はいる？", "調べます。\x1eいりません。"),
                                        ("past", "あしたの天気は？", "あしたは晴れです。\n\n気温は 9 度です。")])
        # もう一度届いても、新しい会話にしない
        n = len(self.out)
        self.fake.push(event("message.user", message_id="u2", role="user", display_text="傘はいる？"))
        self.fake.push(event("message.assistant", message_id="assistant-msg-a3", display_text="いりません。"))
        await asyncio.sleep(0.3)
        self.assertEqual(len(self.out), n)

    async def test_past_goes_back(self):
        """12 件ずつ、抜けも重なりもなく遡る。答えが 2 つある会話が、読む範囲の端で切れても"""
        history = []
        for i in range(50):
            history += [past("user", "u%d" % i, "q%d" % i), past("assistant", "a%d" % i, "1", "u%d" % i),
                        past("assistant", "b%d" % i, "2", "u%d" % i)]
        await self.restart_past(history)
        for n in range(1, 5):
            await self.until("past-more", n)
            self.assertEqual(self.asks(), ["q%d" % i for i in range(50 - 12 * n, 50)])
            history.append(past("user", "new%d" % n, "途中で増えた"))     # 読んでいる間にも会話は増える
            self.lines.put_nowait("past\n")
        await self.until("past-end")
        self.assertEqual(self.asks(), ["q%d" % i for i in range(50)])
        self.assertTrue(all(f[2] == "1\x1e2" for f in self.out if f[0] == "past"))
        self.assertEqual([int(p.split("=")[1]) for _, p in self.fake.asked], [40, 80, 160])

    async def test_past_failure(self):
        self.fake.refuse = "x"
        await self.restart_past(PAST)
        await self.until("past-fail")
        self.fake.refuse = None
        self.lines.put_nowait("past\n")
        await self.until("past-end")
        self.assertEqual(len(self.asks()), 2)

    async def change(self, where, then):
        """main、side（1 番。なければ新しく）、new"""
        where = {"main": "0", "side": "1" if 1 in self.bridge.sides else "new"}.get(where, where)
        self.out.clear()
        self.lines.put_nowait("chat\t" + where + "\n")
        await self.until(then)
        self.assertEqual(self.out[0], ("chat", str(self.bridge.number), self.bridge.tabs()))
        self.assertEqual(self.bridge.number == 0, where == "0")
        self.assertNotIn("offline", self.kinds())
        self.assertNotIn("incoming", self.kinds())

    async def ask(self, text):
        self.out.clear()
        self.lines.put_nowait("send\t" + text + "\n")
        await self.until("end")
        self.assertEqual((self.text(), self.out[-1]), (ANSWER, ("end", "done", "")))

    async def test_side_chat(self):
        """サイドで頼んだことはサイドだけに届き、戻るとそれぞれの会話が出る"""
        await self.ask("main 1")
        await self.change("side", "past-end")
        side = self.bridge.side
        self.assertFalse(os.path.exists(self.side_file))        # まだ無い会話は覚えない
        await self.ask("side 1")
        await self.ask("side 2")
        self.assertEqual(self.fake.sent_to, ["main", side, side])
        with open(self.side_file) as f:
            self.assertEqual(f.read(), "1 %s side 1\n" % side)
        self.out.clear()
        self.fake.push(event("message.assistant", message_id="other", display_text="メインの話"), "main")
        await asyncio.sleep(0.2)
        self.assertEqual(self.out, [])                          # メインの話は、サイドに出ない
        self.fake.history = PAST
        await self.change("main", "past-end")
        self.assertEqual(self.asks(), ["あしたの天気は？", "傘はいる？"])
        await self.ask("main 2")
        self.assertEqual(self.fake.sent_to[-1], "main")
        await self.change("side", "past-hidden")                # 空で返ってきたら、覚えている分を出す
        self.assertEqual(self.asks(), ["side 1", "side 2"])
        await self.change("main", "past-end")
        self.fake.side_history[side] = [past("user", "s1", "side 1"), past("assistant", "t1", "答え", "s1")]
        await self.change("side", "past-end")
        self.assertEqual((self.bridge.side, self.asks()), (side, ["side 1"]))
        self.assertIn("session_id=" + side, self.fake.asked[-1][1])
        await self.change("new", "past-end")
        self.assertNotEqual(self.bridge.side, side)
        self.assertEqual(self.asks(), [])

    async def test_side_chat_without_history(self):
        """履歴の指定が無視されてメインの会話が返ってきたら、出さない。開いてからの分だけを出す"""
        self.fake.history, self.fake.history_ignores_side = PAST, True
        await self.change("side", "past-end")
        await self.ask("side 1")
        await self.change("main", "past-end")
        await self.change("side", "past-hidden")
        self.assertEqual([f for f in self.out if f[0].startswith("past")], [("past", "side 1", ANSWER), ("past-hidden",)])
        await self.ask("side 2")
        await self.change("main", "past-end")
        await self.change("side", "past-hidden")
        self.assertEqual(self.asks(), ["side 1", "side 2"])

    async def test_side_chat_voice(self):
        await self.change("side", "past-end")
        self.out.clear()
        for line in ("voice-start", "voice\t" + "AAAA" * 100, "voice-end"):
            self.lines.put_nowait(line)
        await self.until("end")
        self.assertEqual((self.fake.sent_to, self.text()), ([self.bridge.side], ANSWER))
        self.assertEqual(self.bridge.logs[self.bridge.side], [{"request": SPOKEN, "voice": True, "answers": [ANSWER]}])

    async def test_side_chat_deleted(self):
        await self.change("side", "past-end")
        await self.ask("x")
        side = self.bridge.side
        self.fake.deleted.add(side)
        for line in (("send\ty",), ("voice-start", "voice\t" + "AAAA" * 100, "voice-end")):
            self.bridge.side, self.bridge.made = side, True
            self.out.clear()
            for one in line:
                self.lines.put_nowait(one)
            await self.until("end")
            self.assertEqual(self.out[-1][1:], ("failed", muse_bridge.GONE))
            self.assertNotEqual(self.bridge.side, side)
            await self.ask("新しいほうへ")
        # 覚えていた会話が、開く前に消されていた
        self.bridge.sides[1] = side
        await self.change("main", "past-end")
        await self.change("side", "chat-gone")
        await self.ask("z")
        self.assertNotEqual(self.fake.sent_to[-1], side)
        self.assertNotIn("offline", self.kinds())

    async def test_side_chat_is_not_changed_while_working(self):
        async def script(user, text):
            self.fake.push(event("agent.status", reply_to_message_id=user, activity_code="working"))
        self.fake.script = script
        self.lines.put_nowait("send\tx")
        await self.until("status")
        self.lines.put_nowait("chat\tnew")
        await self.until("chat-busy")
        self.assertIsNone(self.bridge.side)

    def test_side_file(self):
        def load(text):
            os.makedirs(os.path.dirname(self.side_file), exist_ok=True)
            with open(self.side_file, "w", encoding="utf-8") as f:
                f.write(text)
            return muse_bridge.Bridge(None, None, None, self.side_file).sides
        self.assertEqual(load("1 ab-1\n3 c\n"), {1: "ab-1", 3: "c"})
        self.assertEqual(load("1 a\n2 a\n0 b\n5 c\nx d\n4 ../x\n\n"), {1: "a"})
        for bad in ("", "x", "1 あ", "1 " + "a" * 65):
            self.assertEqual(load(bad), {})

    async def test_side_tabs(self):
        """4 つまで覚え、外すと番号が空く"""
        self.out.clear()
        ids = []
        for n in range(1, 5):
            await self.change("new", "past-end")
            self.assertEqual(self.out[0], ("chat", str(n), "\x1e".join(["%d side %d" % (i, i) for i in range(1, n)] + ["%d " % n])))
            self.lines.put_nowait("chat\tnew")                  # まだ何も送っていなければ、増えない
            await self.ask("side %d" % n)
            self.assertEqual(self.bridge.number, n)
            ids.append(self.bridge.side)
        self.assertEqual(self.fake.sent_to, ids)
        self.lines.put_nowait("chat\tnew")
        await self.until("chat-full")
        self.out.clear()
        self.lines.put_nowait("forget\t2")                      # いまの会話ではないので、画面はそのまま
        await self.until("chats")
        self.assertEqual(self.out, [("chats", "1 side 1\x1e3 side 3\x1e4 side 4")])
        self.lines.put_nowait("chat\t2")                        # もう無い
        self.lines.put_nowait("forget\t4")                      # いまの会話を外すと、メインへ
        await self.until("chat")
        self.assertEqual((self.out[1], self.bridge.side), (("chat", "0", "1 side 1\x1e3 side 3"), None))
        self.assertEqual(muse_bridge.Bridge(None, None, None, self.side_file).sides, {1: ids[0], 3: ids[2]})
        await self.change("3", "past-hidden")
        self.assertEqual((self.bridge.side, self.asks()), (ids[2], ["side 3"]))
        await self.change("new", "past-end")
        self.assertEqual(self.out[0], ("chat", "2", "1 side 1\x1e2 \x1e3 side 3"))
        await self.change("main", "past-end")
        self.assertEqual(self.out[0], ("chat", "0", "1 side 1\x1e3 side 3"))  # 何も送らずに離れたサイドは残さない

    async def test_side_names(self):
        """最初のひとことが仮の名前になり、変えた名前は開き直しても残る"""
        def kept():
            return muse_bridge.Bridge(None, None, None, self.side_file).names
        await self.change("new", "past-end")
        await self.ask("旅行の　計画を\\nたてたい" + "あ" * 50)
        first = ("旅行の 計画を たてたい" + "あ" * 50)[:40]
        self.assertIn(("chats", "1 " + first), self.out)
        self.assertEqual(kept(), {1: first})
        await self.ask("ふたつめ")                                 # もう変わらない
        self.assertEqual(kept(), {1: first})
        self.out.clear()
        for bad in ("rename\t1\t  ", "rename\t2\tない", "rename\t0\tメイン", "rename\tx", "rename"):
            self.lines.put_nowait(bad)
        self.lines.put_nowait("rename\t1\t 沖縄 \x1e旅行 ")
        await self.until("chats")
        self.assertEqual(self.out, [("chats", "1 沖縄 旅行")])
        self.assertEqual(kept(), {1: "沖縄 旅行"})
        await self.change("new", "past-end")                      # 送る前に付けた名前も、送ると残る
        self.lines.put_nowait("rename\t2\t本")
        await self.ask("x")
        self.assertEqual(kept(), {1: "沖縄 旅行", 2: "本"})
        self.lines.put_nowait("forget\t2")
        await self.until("chat")
        await self.change("new", "past-end")                      # 空いた番号に、前の名前は残らない
        self.assertEqual(self.out[0], ("chat", "2", "1 沖縄 旅行\x1e2 "))

    def test_past_turns(self):
        odd = [{}, past("assistant", "x", "声かけ"), past("user", "f", "[file:image/png a.png]"),
               {"role": "tool", "message_id": "t", "content": "x"}]
        self.assertEqual(muse_bridge.past_turns(odd), [("x", "", False, ["声かけ"]), ("f", "（添付ファイル）", False, [])])
        self.assertEqual(muse_bridge.in_order(PAST[::-1]), PAST)        # 新しい順で届いても同じ
        self.assertEqual(muse_bridge.in_order(PAST), PAST)

    async def test_options(self):
        self.fake.script = self.fake.ask
        self.lines.put_nowait("send\t" + SPOKEN + "\n")
        await self.until("end")
        self.assertEqual([f for f in self.out if f[0] == "options"], [("options", "はい\x1eいいえ")])
        self.assertEqual("".join(f[1] for f in self.out if f[0] == "text"), "夕方から雨です。**折りたたみ傘**を持っていきますか？")
        self.fake.push(event("widget.state_updated", host_message_id="reply-user-1", widget_id="w-user-1",
                             state={"version": 1, "data": {"selectedText": "はい"}}))
        await self.until("options", 2)
        self.assertEqual(self.out[-1], ("options", ""))

    def test_option_widget(self):
        found = muse_bridge.option_widget
        self.assertEqual(found({"widgets": [option("w", ["a", "b"], "Q[[hatch_widget:w]]")]}), ("w", "Q", ["a", "b"]))
        self.assertIsNone(found({"widgets": [option("w", ["a"], state={"version": 2, "data": {"selectedText": "a"}})]}))
        for bad in (None, "x", [None], [{"kind": "option", "data": "{"}], [option("w", [])], [option("w", ["a"] * 9)],
                    [option("w", [1])], [dict(option("w", ["a"]), data={"options": ["a"], "option_actions": [{}]})]):
            self.assertIsNone(found({"widgets": bad}))
        self.assertEqual([muse_bridge.PLACE.sub("", t) for t in ("a[[hatch_widget:1]]b", "a[[hat", "a[[hatch_widget:1]", "a[1]")],
                         ["ab", "a", "a", "a[1]"])

    def test_plain_characters(self):
        self.assertEqual(muse_bridge.escape("I\u2019m\u202fon\u2011time\u200b.\ufeff\u00a0OK\n"), "I\u2019m on-time. OK\\n")

    async def test_voice_cancel(self):
        self.lines.put_nowait("voice-start\n")
        self.lines.put_nowait("voice\tAAAA\n")
        await asyncio.sleep(0.2)
        self.lines.put_nowait("voice-cancel\n")
        await asyncio.sleep(0.3)
        self.assertEqual((self.fake.voices, self.fake.voice_closed, len(self.bridge.pcm)), ([], 1, 0))
        self.assertEqual(self.kinds(), ["online"])

    async def test_voice_refused(self):
        self.fake.refuse = "Muse とペアリングされていません"
        for line in ("voice-start", "voice\t" + "AAAA" * 100, "voice-end"):
            self.lines.put_nowait(line)
        await self.until("end")
        self.assertEqual(self.out[-1][1], "failed")
        self.assertIn("ペアリング", self.out[-1][2])

    async def test_voice_not_installed(self):
        self.bridge.connect_voice = None
        self.lines.put_nowait("voice-start")
        await self.until("voice-error")
        self.assertIn("skjar-muse-voice", self.out[-1][1])

    async def test_voice_only_takes_a_recording(self):
        def wav(rate, seconds):
            out = io.BytesIO()
            with wave.open(out, "wb") as w:
                w.setnchannels(1)
                w.setsampwidth(2)
                w.setframerate(rate)
                w.writeframes(bytes(2 * rate * seconds))
            return out.getvalue()
        good = wav(16000, 1)
        cases = [(b"x", b"nonsense\n"), (b"x" * 100, None), (wav(8000, 1), None), (wav(16000, 63), None),
                 (b"", b'{"wav_bytes": 99999999}\n'), (b"", b'{"wav_bytes": -1}\n'), (b"", b'{"wav_bytes": true}\n')]
        for body, head in cases:
            reader, writer = await self.fake.connect_voice()
            writer.write((head or json.dumps({"wav_bytes": len(body)}).encode() + b"\n") + body)
            reply = json.loads(await asyncio.wait_for(reader.readline(), 5))
            self.assertFalse(reply["ok"], head)
            writer.close()
        self.assertEqual(self.fake.voices, [])
        self.assertIsNone(muse_voice.check_wav(good))


if __name__ == "__main__":
    unittest.main()
