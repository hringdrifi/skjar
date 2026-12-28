#!/usr/bin/env python3
"""skjar-muse と、Muse Gadget SDK のサービス（musegadget）の橋渡し。

skjar-muse が子プロセスとして起動し、標準入出力で 1 行ずつやり取りする（形は README.md の「橋渡し」）。
サービスとは、SDK が用意しているローカルのソケットで話す。鍵やトークンは読まない。
録音を送ることと過去の会話を読むことは、そのソケットではできないので、muse_voice.py（root で動く。systemd が起動する）に頼む。
SDK と同じ Python で動かす：/opt/musegadget/venv/bin/python -I muse_bridge.py

依頼と答えの対応づけは、SDK の musegadget.muse_turn.MuseTurn に任せる。
"""
import argparse
import asyncio
import base64
import io
import json
import os
import re
import sys
import threading
import time
import wave

from musegadget.muse_turn import AgentStatus, MuseTurn, transcript_text

DEFAULT_SOCKET = "/run/musegadget/musegadget.sock"
DEFAULT_VOICE_SOCKET = "/run/skjar-muse-voice.sock"
MAX_RECORD = 2 * 1024 * 1024
SEND_TIMEOUT_S = 90
VOICE_RATE = 16000
PAST_TURNS = 12         # 一度に並べる、過去の依頼の数
HISTORY = (40, 80, 160, 320)    # 読む件数。遡るたびに増やす
HISTORY_TIMEOUT_S = 60
MAX_PCM = 61 * VOICE_RATE * 2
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


# 日本語のフォントに無くて四角になる、見えない字と特別な空白・ハイフン（英語の文に混ざりやすい）
PLAIN = {c: " " for c in (*range(0x2000, 0x200B), 0x00A0, 0x202F, 0x205F)}
PLAIN.update({c: None for c in (0x00AD, *range(0x200B, 0x2010), *range(0x202A, 0x202F), *range(0x2060, 0x2065),
                                0xFEFF, 0xFE0E, 0xFE0F)})
PLAIN[0x2011] = "-"


def escape(text):
    return text.translate(PLAIN).replace("\\", "\\\\").replace("\n", "\\n").replace("\t", "\\t").replace("\r", "")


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


def user_text(payload):
    """自分の側の文。(文, 声か)。声の行は「認識した文、改行、[file:audio/wav ...]」で、文字になる前は
    [Voice note] か、添付の行だけのことがある"""
    raw = next((payload[k] for k in ("display_text", "content", "text") if isinstance(payload.get(k), str)), "")
    lines = raw.strip().split("\n")
    voice = any(line.strip() == "[Voice note]" or line.startswith("[file:audio/") for line in lines)
    text = "\n".join(line for line in lines
                     if not line.startswith("[file:") and line.strip() != "[Voice note]").strip()
    if raw.strip() and not text and not voice:
        text = "（添付ファイル）"
    return text, voice


# 文の中の、選択肢などを置く場所の印。届いている途中の、閉じていない印も除く
PLACE = re.compile(r"\[\[hatch_widget:.*?\]\]|\[\[(?:hatch_widget:[^\]]*\]?|[a-z_]*)$", re.S)


def unpack(value):
    if isinstance(value, str):
        try:
            value = json.loads(value)
        except ValueError:
            return {}
    return value if isinstance(value, dict) else {}


def option_widget(payload):
    """答えに付いた選択肢。(ID, 問い, [答え, ...])。なければ None。
    形は SDK の esp32/docs/reply-option-selection.md。選んだ答えは、ふつうの文として送ればよい"""
    widgets = payload.get("widgets")
    for w in reversed(widgets if isinstance(widgets, list) else []):
        if not isinstance(w, dict) or w.get("kind") != "option":
            continue
        data, state = unpack(w.get("data")), unpack(w.get("state"))
        labels = data.get("options")
        if data.get("option_actions") or not isinstance(labels, list) or not 0 < len(labels) <= 8 \
                or not all(isinstance(x, str) and x.strip() for x in labels):
            continue
        if state.get("selectedText") or unpack(state.get("data")).get("selectedText"):
            continue            # もう答えた
        title = next((t for t in (w.get("title"), data.get("title")) if isinstance(t, str)), "")
        return w.get("widget_id") or w.get("id"), PLACE.sub("", title).strip(), labels
    return None


def in_order(events):
    """古い順にそろえる。並びは決まりとして書かれていないので、番号か、答えと依頼の前後で見分ける"""
    events = [e for e in events if isinstance(e, dict)]
    for key in ("seq", "created_at", "timestamp"):
        values = [e.get(key) for e in events]
        if values and (all(type(v) in (int, float) for v in values) or all(isinstance(v, str) and v for v in values)):
            return sorted(events, key=lambda e: e[key])
    at = {bare(e.get("message_id") or e.get("id")): i for i, e in enumerate(events)}
    lean = 0
    for i, e in enumerate(events):
        parent = at.get(bare(e.get("reply_to_message_id") or e.get("parent_message_id")))
        if parent is not None and parent != i:
            lean += 1 if parent < i else -1
    return events[::-1] if lean < 0 else events


def message_id(e):
    return bare(e.get("message_id") or e.get("id"))


def past_turns(events):
    """過去の会話（古い順）を、(最初の ID, 依頼, 声か, [答え, ...]) の並びにする"""
    turns = []
    for e in events:
        identifier = message_id(e)
        if not identifier or e.get("display_text_ready") is False:
            continue
        name = e.get("event_name") or e.get("event")
        if e.get("role") == "user" or name == "message.user":
            text, voice = user_text(e)
            if text or voice:
                turns.append((identifier, text, voice, []))
        elif e.get("role") == "assistant" or name == "message.assistant":
            text = e.get("display_text")
            if not isinstance(text, str):
                text = transcript_text(e.get("transcript"), identifier) or e.get("content")
            if not isinstance(text, str) or not text.strip():
                continue
            if not turns:       # 依頼が、読んだ範囲より前にある
                turns.append((identifier, "", False, []))
            turns[-1][3].append(PLACE.sub("", text))
    return turns


class Bridge:
    def __init__(self, connect, emit, connect_voice=None):
        self.connect = connect      # () -> (reader, writer)
        self.connect_voice = connect_voice
        self.voice_link = None      # 話している間に開いておく、muse_voice.py とのつながり
        self.pcm = bytearray()
        self.emit = emit            # emit("text", "...")
        self.online = False
        self.session = None         # 会話の ID。最初に送ったときに分かる
        self.seen = {}              # 見たメッセージの ID（古い順）
        self.sending = None
        self.past = None            # 過去の会話を読む仕事
        self.older = []             # 読んだが、まだ画面に出していない過去の会話（古い順）
        self.shown_from = None      # 画面に出した、いちばん前の会話の ID
        self.step = self.read_count = 0
        self.more = True
        self.rows = None            # 声で頼んだとき：受け取りの返事を待つ間に届いた文。{ID: 文}
        self.voice_ids = ()         # 最後に声で頼んだ文の ID。文字は、返事のあとに届くこともある
        self.spoken = ""
        self.option = None          # 出している選択肢の ID
        self.clear()

    def clear(self):
        self.turn = None
        self.announced = False      # 画面に点を出した
        self.muted = False          # 待つのをやめた（届いても出さない）
        self.mine = False
        self.started = 0.0
        self.shown = []             # 画面に出した文。(ID, 文) の並び
        self.status = None
        self.question = ""          # 選択肢の問い。答えの文がないときに出す

    def remember(self, identifier):
        self.seen[identifier] = None
        while len(self.seen) > 2048:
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
        now = [(key, PLACE.sub("", reply.text)) for key, reply in self.turn.replies.items()]
        now = [(key, text) for key, text in now if text.strip()]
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
            self.show_options(name, payload)
        except ValueError as exc:
            print("muse bridge: " + str(exc), file=sys.stderr)
            self.finish("failed", "答えが長すぎるか、読めない形でした。続きはスマホの Muse アプリで見てください。")

    def show_options(self, name, payload):
        if name == "widget.state_updated":
            state = unpack(payload.get("state"))
            if self.option and payload.get("widget_id") == self.option and unpack(state.get("data")).get("selectedText"):
                self.option = None      # スマホで答えた
                self.emit("options", "")
            return
        found = option_widget(payload) if name in MESSAGE_EVENTS and not self.muted else None
        if found and found[0] and found[0] != self.option:
            self.option, self.question = found[0], found[1]
            if self.turn is not None:
                self.announce("incoming")
            self.emit("options", "\x1e".join(label.replace("\x1e", "") for label in found[2]))

    def show_spoken(self, text):
        """声で頼んだことの文字が届いたら、依頼として出す"""
        if text and text != self.spoken:
            self.spoken = text
            self.emit("request", text)

    def on_user(self, payload, identifier):
        text, voice = user_text(payload)
        if identifier and payload.get("display_text_ready") is not False:
            # 受け取りの返事（ack）より先に届くことも、あとから文字が入ることもある
            if identifier in self.voice_ids:
                self.show_spoken(text)
            elif self.rows is not None and text and len(self.rows) < 32:
                self.rows[identifier] = text
        if not identifier or identifier in self.seen or payload.get("display_text_ready") is False:
            return
        self.remember(identifier)
        # 自分が送った文は、受け取りの返事（ack）より先に届くことがある。turn があるので、ここでは出ない
        if self.turn is None and (text or voice):
            self.begin(mine=False)
            self.turn.acknowledge({"message_id": identifier})
            if voice and not text:      # スマホで話した分。文字は、このあと届く
                self.voice_ids, self.rows, self.spoken = (identifier,), None, ""
                self.announce("incoming-voice")
            else:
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
            self.emit("text", self.question or "（文字の返事はありませんでした）")

    # ---- 画面から ----

    def command(self, line):
        kind, _, text = line.rstrip("\r\n").partition("\t")
        if kind == "send":
            self.start_send(unescape(text))
        elif kind == "stop" and self.turn is not None:
            self.muted = True
        elif kind == "past":
            self.ask_past()
        elif kind == "voice-start":
            self.start_voice()
        elif kind == "voice":
            if len(self.pcm) < MAX_PCM:
                self.pcm += base64.b64decode(text)
        elif kind == "voice-end":
            self.start_send(None, bytes(self.pcm[:MAX_PCM]))
            self.pcm.clear()
        elif kind == "voice-cancel":
            self.drop_voice()

    def drop_voice(self):
        link, self.voice_link = self.voice_link, None
        self.pcm.clear()
        if link is not None:
            link.add_done_callback(close_link)
            if not link.done():
                link.cancel()

    def start_voice(self):
        """話し始めたときに呼ぶ。つなぐだけで muse_voice.py が起動し、話している間に Muse へつないでおく"""
        self.drop_voice()

        async def connect():
            if self.connect_voice is None:
                raise FileNotFoundError
            return await self.connect_voice()

        def connected(link):
            if link.cancelled() or not link.exception():
                return
            exc = link.exception()
            print("muse bridge: voice: %s: %s" % (type(exc).__name__, exc), file=sys.stderr)
            if self.voice_link is link:
                self.voice_link = None
                self.emit("voice-error", "声を送るサービスを使う権限がありません" if isinstance(exc, PermissionError)
                          else "声を送るサービス（skjar-muse-voice）が動いていません")

        self.voice_link = asyncio.ensure_future(connect())
        self.voice_link.add_done_callback(connected)

    def start_send(self, text, pcm=None):
        if not self.online or self.sending is not None:
            self.drop_voice()
            self.emit("end", "failed", "まだ送れません。つながってから、もう一度送ってください。")
            return
        self.begin(mine=True)
        self.announced = True       # 点は、画面の側がもう出している
        if pcm is not None:
            self.rows, self.voice_ids, self.spoken = {}, (), ""
        self.sending = asyncio.ensure_future(self.send(text, pcm, self.turn))

    async def send(self, text, pcm, turn):
        try:
            asked = self.request({"message": text}) if pcm is None else self.request_voice(pcm)
            response = await asyncio.wait_for(asked, SEND_TIMEOUT_S)
            result = response.get("result", response)
            for key in ("message_id", "reply_to_message_id"):
                if bare(result.get(key)):
                    self.remember(bare(result[key]))
            if pcm is not None:
                rows, self.rows = self.rows or {}, None
                self.voice_ids = tuple(filter(None, (bare(result.get(k))
                                                     for k in ("message_id", "reply_to_message_id"))))
                for key in self.voice_ids:
                    self.show_spoken(rows.get(key, ""))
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

    async def request_voice(self, pcm):
        link, self.voice_link = self.voice_link, None
        if link is None:
            raise Refused("声を送るサービスにつながっていません")
        try:
            reader, writer = await link
        except OSError:
            raise Refused("声を送るサービスにつながりません") from None
        try:
            out = io.BytesIO()
            with wave.open(out, "wb") as w:
                w.setnchannels(1)
                w.setsampwidth(2)
                w.setframerate(VOICE_RATE)
                w.writeframes(pcm)
            data = out.getvalue()
            writer.write(json.dumps({"wav_bytes": len(data)}).encode() + b"\n" + data)
            await writer.drain()
            reply = await read_record(reader)
        finally:
            writer.close()
        if not reply.get("ok"):
            if reply.get("unsure"):
                raise ValueError(reply.get("error"))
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
            if self.past is None:
                self.ask_past()
            while True:
                record = await read_record(reader)
                if isinstance(record.get("event"), dict):
                    self.on_event(record["event"])
        finally:
            writer.close()

    def ask_past(self):
        if self.connect_voice is not None and (self.past is None or self.past.done()):
            self.past = asyncio.ensure_future(self.show_past())

    async def show_past(self):
        """過去の会話を、新しいほうから順に渡す（画面は、いつも左の端に足す）。読めなくても、会話には困らない"""
        problem = None
        try:
            while len(self.older) < PAST_TURNS and self.more:
                await asyncio.wait_for(self.read_older(), HISTORY_TIMEOUT_S)
        except (OSError, ValueError, Refused, asyncio.TimeoutError) as exc:
            print("muse bridge: history: %s: %s" % (type(exc).__name__, exc), file=sys.stderr)
            problem = exc
        batch, self.older = self.older[-PAST_TURNS:], self.older[:-PAST_TURNS]
        if batch:
            self.shown_from = {batch[0][0]}
        for _, text, voice, answers in reversed(batch):
            self.emit("past-voice" if voice else "past", text, "\x1e".join(a.replace("\x1e", "") for a in answers))
        self.emit("past-fail" if problem and not batch else "past-more" if self.older or self.more else "past-end")

    async def read_older(self):
        """もっと前まで読み、まだ画面に出していない分を self.older に置く。

        SDK の資料には、続きから読む方法が書かれていない。件数を増やして読み直し、出した所より前だけを取る。
        """
        events, more = await self.read_past(HISTORY[self.step])
        events = [e for e in in_order(events) if message_id(e)]
        shown = self.shown_from if self.shown_from is not None else set(self.seen)
        for e in events:            # あとからもう一度届いても、新しい会話にしない
            self.remember(message_id(e))
        cut = next((i for i, e in enumerate(events) if message_id(e) in shown), None)
        self.step += 1
        self.more = more and self.step < len(HISTORY) and len(events) > self.read_count
        self.read_count = len(events)
        if cut is None and self.shown_from is not None:
            self.more = False       # 出した所が見つからない。間が抜けるので、足さない
            return
        self.older = past_turns(events[:cut])
        if self.more and self.older:
            self.older.pop(0)       # いちばん前は、途中で切れているかもしれない。次に読んだときに出す

    async def read_past(self, limit):
        reader, writer = await self.connect_voice()
        try:
            writer.write(json.dumps({"op": "history", "limit": limit}).encode() + b"\n")
            await writer.drain()
            reply = await read_record(reader)
        finally:
            writer.close()
        if not reply.get("ok") or not isinstance(reply.get("events"), list):
            raise Refused(reply.get("error") or "no events")
        return reply["events"], reply.get("more") is True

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
            self.drop_voice()
            for task in tasks + [t for t in (self.sending, self.past) if t]:
                task.cancel()
            await asyncio.gather(*tasks, return_exceptions=True)


class Refused(Exception):
    pass


def close_link(link):
    if not link.cancelled() and not link.exception():
        link.result()[1].close()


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


def serve(connect, connect_voice=None):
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
        await Bridge(connect, emit, connect_voice).run(lines)

    try:
        asyncio.run(main())
    except (KeyboardInterrupt, BrokenPipeError):
        pass


if __name__ == "__main__":
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--socket", default=os.environ.get("MUSEGADGET_SOCKET") or DEFAULT_SOCKET)
    ap.add_argument("--voice-socket", default=DEFAULT_VOICE_SOCKET)
    args = ap.parse_args()
    serve(lambda: asyncio.open_unix_connection(args.socket, limit=MAX_RECORD),
          lambda: asyncio.open_unix_connection(args.voice_socket, limit=MAX_RECORD))
