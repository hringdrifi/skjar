#!/usr/bin/env python3
"""skjar-muse と、Muse Gadget SDK のサービス（musegadget）の橋渡し。

skjar-muse が子プロセスとして起動し、標準入出力で 1 行ずつやり取りする（形は README.md の「橋渡し」）。
サービスとは、SDK が用意しているローカルのソケットで話す。鍵やトークンは読まない。
SDK と同じ Python で動かす：/opt/musegadget/venv/bin/python -I muse_bridge.py

依頼と答えの対応づけは、SDK の musegadget.muse_turn.MuseTurn に任せる。
"""
import argparse
import asyncio
import json
import os
import sys
import threading
import time

from musegadget.muse_turn import AgentStatus, MuseTurn

DEFAULT_SOCKET = "/run/musegadget/musegadget.sock"
MAX_RECORD = 2 * 1024 * 1024
SEND_TIMEOUT_S = 90
READY_TIMEOUT_S = 90
SILENT_S = 180          # 送ったあと、何も届かないまま待つ長さ
TURN_TIMEOUT_S = 30 * 60
RETRY_S = (2, 5, 10, 30)
MESSAGE_EVENTS = ("delta.message_start", "delta.text_append", "delta.message_done", "message.assistant")
ACTIVITY = {
    "thinking": "考えています", "planning": "進め方を考えています", "researching": "調べています",
    "responding": "答えを書いています", "generating": "答えを書いています", "speaking": "答えを書いています",
    "executing": "作業しています", "working": "作業しています", "processing": "作業しています",
}


def escape(text):
    return text.replace("\\", "\\\\").replace("\n", "\\n").replace("\t", "\\t").replace("\r", "")


def unescape(text):
    out, i = [], 0
    while i < len(text):
        c = text[i]
        if c == "\\" and i + 1 < len(text):
            i += 1
            c = {"n": "\n", "t": "\t"}.get(text[i], text[i])
        out.append(c)
        i += 1
    return "".join(out)


def bare(identifier):
    """完成した行は、同じ答えを assistant-msg- 付きの ID で呼ぶ"""
    if not isinstance(identifier, str) or not identifier:
        return None
    return identifier.removeprefix("assistant-msg-") if hasattr(str, "removeprefix") else (
        identifier[14:] if identifier.startswith("assistant-msg-") else identifier)


class Bridge:
    def __init__(self, connect, emit):
        self.connect = connect      # () -> (reader, writer)
        self.emit = emit            # emit("text", "...")
        self.online = False
        self.session = None         # 会話の ID。最初に送ったときに分かる
        self.seen = {}              # 見たメッセージの ID（古い順）
        self.sending = None
        self.clear()

    def clear(self):
        self.turn = None
        self.announced = False      # 画面に点を出した
        self.muted = False          # 待つのをやめた（届いても出さない）
        self.mine = False
        self.started = 0.0
        self.shown = []             # 画面に出した文。(ID, 文) の並び
        self.status = None

    def remember(self, identifier):
        self.seen[identifier] = None
        while len(self.seen) > 512:
            del self.seen[next(iter(self.seen))]

    # ---- 画面へ ----

    def announce(self, kind, text=""):
        if not self.announced:
            self.announced = True
            self.emit(kind, text)

    def finish(self, state, text=""):
        if self.announced and not self.muted:
            self.emit("end", state, text)
        self.clear()

    def show_replies(self):
        now = [(key, reply.text) for key, reply in self.turn.replies.items() if reply.text.strip()]
        if now == self.shown or self.muted:
            return
        if now:
            self.announce("incoming")
            if self.status != ACTIVITY["responding"]:
                self.status = ACTIVITY["responding"]
                self.emit("status", self.status)
        old = self.shown
        n = len(old)
        # 最後の文に続きが付いた・新しい文が増えただけなら、増えた分だけ送る。ほかは全部送り直す
        if not (len(now) >= n and now[:max(n - 1, 0)] == old[:max(n - 1, 0)]
                and (n == 0 or (now[n - 1][0] == old[-1][0] and now[n - 1][1].startswith(old[-1][1])))):
            self.emit("clear")
            old, n = [], 0
        for i, (_, text) in enumerate(now):
            if i < n - 1:
                continue
            if i >= n:
                if i > 0:
                    self.emit("block")
                self.emit("text", text)
            elif len(text) > len(old[i][1]):
                self.emit("text", text[len(old[i][1]):])
        self.shown = now

    def progress(self, events):
        for item in events:
            if isinstance(item, AgentStatus) and not self.muted and self.announced:
                text = " ".join((item.activity_text or ACTIVITY.get(item.activity_code or "", "")).split())[:120]
                if text and text != self.status:
                    self.status = text
                    self.emit("status", text)
        self.show_replies()

    # ---- サービスから ----

    def begin(self, mine):
        self.clear()
        self.turn = MuseTurn(self.session)
        self.mine = mine
        self.started = time.monotonic()

    def on_event(self, event):
        payload = event.get("payload")
        if event.get("type") != "event" or not isinstance(payload, dict):
            return
        session = payload.get("session_id") or event.get("session_id")
        if session and self.session and session != self.session:
            return
        name = event.get("event")
        identifier = bare(payload.get("message_id") or event.get("message_id") or payload.get("id"))
        try:
            if name == "message.user":
                self.on_user(payload, identifier)
            elif name in MESSAGE_EVENTS and payload.get("role") != "user" and identifier:
                if self.turn is None and identifier not in self.seen:
                    # 頼んでいないのに届いた答え（Muse からの声かけ、スマホで頼んだことの返事）
                    self.begin(mine=False)
                    parent = payload.get("reply_to_message_id") or payload.get("parent_message_id")
                    self.turn.acknowledge({"message_id": parent or "skjar-incoming"})
                self.remember(identifier)
            if self.turn is not None:
                self.progress(self.turn.feed(event))
        except ValueError as exc:
            print("muse bridge: " + str(exc), file=sys.stderr)
            self.finish("failed", "答えが長すぎるか、読めない形でした。続きはスマホの Muse アプリで見てください。")

    def on_user(self, payload, identifier):
        if not identifier or identifier in self.seen or payload.get("display_text_ready") is False:
            return
        self.remember(identifier)
        text = next((payload[k] for k in ("display_text", "content", "text") if isinstance(payload.get(k), str)), "")
        # 自分が送った文は、受け取りの返事（ack）より先に届くことがある。turn があるので、ここでは出ない
        if self.turn is None and text.strip():
            self.begin(mine=False)
            self.turn.acknowledge({"message_id": identifier})
            self.announce("incoming", text)

    def check_done(self):
        """0.1 秒ごとに呼ぶ"""
        turn = self.turn
        if turn is None or self.sending is not None:
            return
        now = time.monotonic()
        if turn.complete(now):
            if self.shown or not self.mine:
                return self.finish("done")
            if turn.settled(now):
                self.emit_empty()
                return self.finish("done")
            if now - turn.last_activity > SILENT_S:
                return self.finish("failed", "返事が届きませんでした。スマホの Muse アプリも見てください。")
        if now - self.started > TURN_TIMEOUT_S:
            self.finish("failed", "長くかかっているので、ここでは待つのをやめました。続きはスマホの Muse アプリで見られます。")

    def emit_empty(self):
        if not self.muted:
            self.emit("text", "（文字の返事はありませんでした）")

    # ---- 画面から ----

    def command(self, line):
        kind, _, text = line.rstrip("\r\n").partition("\t")
        if kind == "send":
            self.start_send(unescape(text))
        elif kind == "stop" and self.turn is not None:
            self.muted = True

    def start_send(self, text):
        if not self.online or self.sending is not None:
            self.emit("end", "failed", "まだ送れません。つながってから、もう一度送ってください。")
            return
        self.begin(mine=True)
        self.announced = True       # 点は、画面の側がもう出している
        self.sending = asyncio.ensure_future(self.send(text, self.turn))

    async def send(self, text, turn):
        try:
            response = await asyncio.wait_for(self.request({"message": text}), SEND_TIMEOUT_S)
            result = response.get("result", response)
            for key in ("message_id", "reply_to_message_id"):
                if bare(result.get(key)):
                    self.remember(bare(result[key]))
            if self.turn is turn:
                events = turn.acknowledge(response)
                self.session = self.session or turn.session_id
                self.progress(events)
        except Refused as exc:
            if self.turn is turn:
                self.finish("failed", "送れませんでした：" + str(exc))
        except (OSError, ValueError, AttributeError, asyncio.TimeoutError) as exc:
            print("muse bridge: send: %s: %s" % (type(exc).__name__, exc), file=sys.stderr)
            if self.turn is turn:
                # 二重に頼まないように、自動では送り直さない
                self.finish("failed", "届いたかどうか分かりません。送り直す前に、スマホの Muse アプリを見てください。")
        finally:
            self.sending = None

    async def request(self, value):
        reader, writer = await self.connect()
        try:
            writer.write(json.dumps(value).encode() + b"\n")
            await writer.drain()
            reply = await read_record(reader)
        finally:
            writer.close()
        if not reply.get("ok"):
            raise Refused(reply.get("error") or "status %s" % reply.get("status"))
        if not isinstance(reply.get("response"), dict):
            raise ValueError("no acknowledgement")
        return reply["response"]

    # ---- つなぎ続ける ----

    async def follow(self):
        """会話を購読する。切れたら例外"""
        reader, writer = await self.connect()
        try:
            writer.write(b'{"op": "subscribe_chat"}\n')
            await writer.drain()
            if (await asyncio.wait_for(read_record(reader), READY_TIMEOUT_S)).get("type") != "ready":
                raise ValueError("the musegadget service is too old")
            self.online = True
            self.emit("online")
            while True:
                record = await read_record(reader)
                if isinstance(record.get("event"), dict):
                    self.on_event(record["event"])
        finally:
            writer.close()

    async def keep_following(self):
        tries = 0
        while True:
            try:
                await self.follow()
            except (OSError, ValueError, asyncio.TimeoutError) as exc:
                print("muse bridge: %s: %s" % (type(exc).__name__, exc), file=sys.stderr)
                if isinstance(exc, FileNotFoundError):
                    reason = "musegadget のサービスが動いていません"
                elif isinstance(exc, PermissionError):
                    reason = "musegadget を使う権限がありません（グループを確かめてください）"
                else:
                    reason = "Muse につないでいます"
                if self.online:
                    tries = 0
                self.online = False
                self.finish("failed", "Muse とのつながりが切れました。続きはスマホの Muse アプリで見られることがあります。")
                self.emit("offline", reason)
            await asyncio.sleep(RETRY_S[min(tries, len(RETRY_S) - 1)])
            tries += 1

    async def run(self, lines):
        """lines：画面からの行が入る asyncio.Queue。None で終わる"""
        async def tick():
            while True:
                await asyncio.sleep(0.1)
                self.check_done()

        async def commands():
            while True:
                line = await lines.get()
                if line is None:
                    return
                self.command(line)

        tasks = [asyncio.ensure_future(t()) for t in (commands, self.keep_following, tick)]
        try:
            done, _ = await asyncio.wait(tasks, return_when=asyncio.FIRST_COMPLETED)
            for task in done:
                task.result()
        finally:
            for task in tasks + ([self.sending] if self.sending else []):
                task.cancel()
            await asyncio.gather(*tasks, return_exceptions=True)


class Refused(Exception):
    pass


async def read_record(reader):
    line = await reader.readline()
    if not line:
        raise ConnectionError("the musegadget service closed the connection")
    value = json.loads(line)
    if not isinstance(value, dict):
        raise ValueError("unexpected answer from the musegadget service")
    if value.get("type") == "error":
        raise ConnectionError(value.get("error"))
    return value


def serve(connect):
    """標準入出力で動かす"""
    for stream in (sys.stdin, sys.stdout, sys.stderr):
        stream.reconfigure(encoding="utf-8", errors="replace", newline="\n")

    def emit(*fields):
        sys.stdout.write("\t".join(escape(f) for f in fields) + "\n")
        sys.stdout.flush()

    async def main():
        loop, lines = asyncio.get_running_loop(), asyncio.Queue()

        def read():
            try:
                for line in sys.stdin:
                    loop.call_soon_threadsafe(lines.put_nowait, line)
                loop.call_soon_threadsafe(lines.put_nowait, None)
            except RuntimeError:
                pass        # もう終わっている

        threading.Thread(target=read, daemon=True).start()
        await Bridge(connect, emit).run(lines)

    try:
        asyncio.run(main())
    except (KeyboardInterrupt, BrokenPipeError):
        pass


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--socket", default=os.environ.get("MUSEGADGET_SOCKET") or DEFAULT_SOCKET)
    path = ap.parse_args().socket
    serve(lambda: asyncio.open_unix_connection(path, limit=MAX_RECORD))
