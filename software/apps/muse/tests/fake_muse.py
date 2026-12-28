#!/usr/bin/env python3
"""にせの musegadget のサービス。橋渡し（bridge/muse_bridge.py）を、Muse なしで試すため。

そのまま動かすと、にせのサービスにつないだ橋渡しになる。skjar-muse の窓で試すとき：

    set MUSEGADGET_SRC=<muse-gadget-sdk>\\linux\\src
    build-windows\\skjar-muse.exe --zoom 75 --bridge "python apps\\muse\\tests\\fake_muse.py"
"""
import asyncio
import contextlib
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "bridge"))
if os.environ.get("MUSEGADGET_SRC"):
    sys.path.insert(0, os.environ["MUSEGADGET_SRC"])

ANSWER = ("こんにちは。SKJÁR からの文字が、ちゃんと届いています。\n\n"
          "これは、にせのサービスが返している決まった文です。")
SPOKEN = "きょうの予定を教えて"


def event(name, session="main", **payload):
    return {"type": "event", "event": name, "payload": dict(payload, session_id=session)}


class FakeMuse:
    def __init__(self, pace=0.0):
        self.pace = pace
        self.received = []
        self.subscribers = []       # (writer, 会話)
        self.chats = {"main"}       # Muse にある会話
        self.deleted = set()
        self.sent_to = []           # 届いた会話。received と voices を合わせた順
        self.side_history = {}      # {サイドチャットの ID: 過去の会話}
        self.history_ignores_side = False
        self.script = self.answer   # (user_id, text) を受けて、出来事を流す
        self.refuse = None
        self.voices = []            # 届いた WAV
        self.history = []           # 過去の会話（SDK の chat_events の形）
        self.asked = []
        self.voice_opened = 0
        self.voice_closed = 0

    async def start(self):
        self.server = await asyncio.start_server(self.handle, "127.0.0.1", 0)
        self.port = self.server.sockets[0].getsockname()[1]

    async def connect(self):
        return await asyncio.open_connection("127.0.0.1", self.port, limit=2 * 1024 * 1024)

    async def connect_voice(self):
        """本物の muse_voice.py の受け渡しを通す。Muse へのつながりだけが、にせもの"""
        import muse_voice

        async def handle(reader, writer):
            await muse_voice.serve_one(reader, writer, self.voice_session)
        server = await asyncio.start_server(handle, "127.0.0.1", 0)
        try:
            return await asyncio.open_connection("127.0.0.1", server.sockets[0].getsockname()[1])
        finally:
            server.close()

    @contextlib.asynccontextmanager
    async def voice_session(self):
        import muse_voice

        if self.refuse:
            raise muse_voice.Problem(self.refuse)
        self.voice_opened += 1
        try:
            yield self
        finally:
            self.voice_closed += 1

    @staticmethod
    def _http_headers():
        return []

    async def request(self, method, path, headers=None):
        self.asked.append((method, path))
        query = dict(part.split("=") for part in path.split("?")[1].split("&"))
        limit, history = int(query["limit"]), self.history
        if "session_id" in query and not self.history_ignores_side:
            history = [dict(e, session_id=query["session_id"]) for e in self.side_history.get(query["session_id"], [])]
        return {"ok": True, "status": 200, "response": {"ok": True, "result": {
            "chat_events": history[-limit:], "has_more": len(history) > limit}}}

    def take(self, chat):
        """この会話あてに届いた。初めての ID なら、会話ができる"""
        self.sent_to.append(chat)
        self.chats.add(chat)
        return {"session_id": chat, "is_thread": chat != "main"}

    async def send_voice(self, wav, session_id=None, output_modality=None):
        chat = session_id or "main"
        if chat in self.deleted:
            return {"ok": False, "status": 404}
        where = self.take(chat)
        self.voices.append(wav)
        user = "voice-%d" % len(self.voices)
        # 文字になるのは、少しあと
        self.push(event("message.user", message_id=user, role="user", display_text="[file:audio/wav workspace/voice_note.wav]"))

        async def later():
            await asyncio.sleep(max(self.pace * 40, 0.05))
            self.push(event("message.user", message_id=user, role="user",
                            display_text=SPOKEN + "\n[file:audio/wav workspace/voice_note.wav]"))
            await self.script(user, SPOKEN)
        asyncio.ensure_future(later())
        return {"ok": True, "status": 200, "response": {"result": {"message_id": user, **where}}}

    def push(self, value, chat=None):
        """chat を書かなければ、最後に届いた会話へ"""
        chat = chat or (self.sent_to[-1] if self.sent_to else "main")
        value["payload"]["session_id"] = chat
        for writer, wanted in self.subscribers:
            if wanted != chat:
                continue
            writer.write(json.dumps({"type": "chat_event", "event": value}).encode() + b"\n")

    def drop(self):
        for writer, _ in self.subscribers:
            writer.close()
        self.subscribers = []

    async def handle(self, reader, writer):
        line = await reader.readline()
        request = json.loads(line) if line else {}
        if request.get("op") == "subscribe_chat":
            chat = request.get("session_id") or "main"
            if chat not in self.chats or chat in self.deleted:
                writer.write(b'{"type": "error", "error": "Muse request /chat/subscribe failed: HTTP 404"}\n')
                writer.close()
                return
            writer.write(b'{"type": "ready"}\n')
            self.subscribers.append((writer, chat))
            return
        if self.refuse:
            writer.write(json.dumps({"ok": False, "error": self.refuse}).encode() + b"\n")
        elif request.get("session_id") in self.deleted:
            writer.write(b'{"ok": false, "status": 404}\n')
        else:
            where = self.take(request.get("session_id") or "main")
            self.received.append(request["message"])
            user = "user-%d" % len(self.received)
            # 自分の文は、受け取りの返事より先に購読へ流れることがある
            self.push(event("message.user", message_id=user, role="user", display_text=request["message"]))
            writer.write(json.dumps({"ok": True, "status": 200, "response": {
                "result": {"message_id": user, **where}}}).encode() + b"\n")
            asyncio.ensure_future(self.script(user, request["message"]))
        await writer.drain()
        writer.close()

    async def reply(self, identifier, parent, text, step=1):
        self.push(event("delta.message_start", message_id=identifier, reply_to_message_id=parent))
        for i in range(0, len(text), step):
            self.push(event("delta.text_append", message_id=identifier, reply_to_message_id=parent, text=text[i:i + step]))
            await asyncio.sleep(self.pace)
        self.push(event("delta.message_done", message_id=identifier, reply_to_message_id=parent, display_text=text))
        self.push(event("message.assistant", message_id="assistant-msg-" + identifier, reply_to_message_id=parent,
                        display_text=text))

    async def answer(self, user, text):
        self.push(event("agent.status", reply_to_message_id=user, activity_code="thinking"))
        await asyncio.sleep(self.pace * 60)
        await self.reply("reply-" + user, user, ANSWER)
        self.push(event("task.status", reply_to_message_id=user, task_id="t", status="completed"))


    async def ask(self, user, text):
        """選択肢つきで聞き返す"""
        if text != SPOKEN:
            return await self.reply("reply-" + user, user, "わかりました。「%s」ですね。" % text)
        self.push(event("agent.status", reply_to_message_id=user, activity_code="thinking"))
        await asyncio.sleep(self.pace * 60)
        ask = "夕方から雨です。**折りたたみ傘**を持っていきますか？"
        self.push(event("message.assistant", message_id="assistant-msg-reply-" + user, reply_to_message_id=user,
                        display_text=ask + "[[hatch_widget:w1]]", widgets=[option("w-" + user, ["はい", "いいえ"])]))
        self.push(event("task.status", reply_to_message_id=user, task_id="t", status="completed"))


def option(identifier, labels, title="", state=None):
    return {"kind": "option", "widget_id": identifier, "title": title, "data": json.dumps({"options": labels}),
            "state": state or {}}


def past(role, identifier, text, parent=None):
    return {"event_name": "message." + role, "role": role, "message_id": identifier, "display_text": text,
            "reply_to_message_id": parent}


PAST = [past("user", "u1", "あしたの天気は？"), past("assistant", "a1", "あしたは晴れです。\n\n気温は 9 度です。", "u1"),
        past("user", "u2", "傘はいる？\n[file:audio/wav workspace/x.wav]"), past("assistant", "a2", "調べます。", "u2"),
        past("assistant", "a3", "いりません。", "u2")]


if __name__ == "__main__":
    import muse_bridge

    fake = FakeMuse(pace=0.025)
    if "--ask" in sys.argv:         # 声で頼むと、選択肢つきで聞き返す
        fake.script = fake.ask
        sys.argv.remove("--ask")
    fake.history = [e for i in range(60) for e in (past("user", "x%d" % i, "%d 番目の依頼" % (i + 1)),
                                                   past("assistant", "y%d" % i, "%d 番目の答えです。" % (i + 1), "x%d" % i))]
    fake.history += PAST
    started = []

    async def connect():
        if not started:
            started.append(True)
            await fake.start()
        return await fake.connect()

    muse_bridge.serve(connect, fake.connect_voice)
