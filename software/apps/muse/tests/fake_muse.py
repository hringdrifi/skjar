#!/usr/bin/env python3
"""にせの musegadget のサービス。橋渡し（bridge/muse_bridge.py）を、Muse なしで試すため。

そのまま動かすと、にせのサービスにつないだ橋渡しになる。skjar-muse の窓で試すとき：

    set MUSEGADGET_SRC=<muse-gadget-sdk>\\linux\\src
    build-windows\\skjar-muse.exe --zoom 75 --bridge "python apps\\muse\\tests\\fake_muse.py"
"""
import asyncio
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "bridge"))
if os.environ.get("MUSEGADGET_SRC"):
    sys.path.insert(0, os.environ["MUSEGADGET_SRC"])

ANSWER = ("こんにちは。SKJÁR からの文字が、ちゃんと届いています。\n\n"
          "これは、にせのサービスが返している決まった文です。")


def event(name, session="main", **payload):
    return {"type": "event", "event": name, "payload": dict(payload, session_id=session)}


class FakeMuse:
    def __init__(self, pace=0.0):
        self.pace = pace
        self.received = []
        self.subscribers = []
        self.script = self.answer   # (user_id, text) を受けて、出来事を流す
        self.refuse = None

    async def start(self):
        self.server = await asyncio.start_server(self.handle, "127.0.0.1", 0)
        self.port = self.server.sockets[0].getsockname()[1]

    async def connect(self):
        return await asyncio.open_connection("127.0.0.1", self.port, limit=2 * 1024 * 1024)

    def push(self, value):
        for writer in self.subscribers:
            writer.write(json.dumps({"type": "chat_event", "event": value}).encode() + b"\n")

    def drop(self):
        for writer in self.subscribers:
            writer.close()
        self.subscribers = []

    async def handle(self, reader, writer):
        line = await reader.readline()
        request = json.loads(line) if line else {}
        if request.get("op") == "subscribe_chat":
            writer.write(b'{"type": "ready"}\n')
            self.subscribers.append(writer)
            return
        if self.refuse:
            writer.write(json.dumps({"ok": False, "error": self.refuse}).encode() + b"\n")
        else:
            self.received.append(request["message"])
            user = "user-%d" % len(self.received)
            # 自分の文は、受け取りの返事より先に購読へ流れることがある
            self.push(event("message.user", message_id=user, role="user", display_text=request["message"]))
            writer.write(json.dumps({"ok": True, "status": 200, "response": {
                "result": {"message_id": user, "session_id": "main"}}}).encode() + b"\n")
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


if __name__ == "__main__":
    import muse_bridge

    fake = FakeMuse(pace=0.025)
    started = []

    async def connect():
        if not started:
            started.append(True)
            await fake.start()
        return await fake.connect()

    muse_bridge.serve(connect)
