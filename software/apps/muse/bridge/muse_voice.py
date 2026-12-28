#!/usr/bin/env python3
"""録音を 1 つ Muse に送るか、最近の会話を 1 回読んで、終わる小さなプログラム（skjar-muse 用）。

SDK のサービス（musegadget）のソケットでは、録音を送ることも、過去の会話を読むこともできないので、ペアリングの情報を読み、Muse へ自分でつなぐ。
その情報は root しか読めないため、これだけを root で動かす。systemd（skjar-muse-voice.socket）が、
つなぐたびに起動する。ふだんは動いていない。

できることは「WAV を 1 つ、会話に音声メモとして送る」と「会話の、最近の分を読む」だけ。Muse からの命令は受けず（デバイスとして
登録しない）、鍵やトークンは画面のアプリにも記録にも出さず、ファイルも書かない。

標準入出力（ソケット）でのやり取り：
  受ける  {"wav_bytes": 数}（1 行）のあとに、その長さの WAV（16 kHz・16 ビット・モノラル）
  返す    {"ok": true, "status": 200, "response": {...}} か {"ok": false, "error": "...", "unsure": true/false,
        "status": 番号か null}（1 行）
  {"op": "history", "limit": 件数}（1 行）なら、録音の代わりに最近の会話を読み、
    {"ok": true, "events": [...], "more": true/false} を返す
  どちらも "session_id" を付けると、いつもの会話（メイン）ではなく、そのサイドチャットに向ける。
  長さの行が来る前に相手が閉じたら、何も送らずに終わる。
"""
import asyncio
import contextlib
import io
import json
import re
import socket
import sys
import wave

MAX_WAV = 2 * 1024 * 1024       # SDK の上限
MAX_SECONDS = 62
WAIT_S = 90                     # 話し始めてから、録音が届くまで
CONNECT_S = 30
HISTORY_MAX = 320               # 一度に読む会話の件数
SESSION_ID = re.compile(r"[A-Za-z0-9-]{1,64}")     # SDK の決まりと同じ
HISTORY_LESS = (12, 4)          # 40 件以下の頼みで、返事が SDK の上限（1 MB）を超えたら減らす


class Problem(Exception):
    """画面に出してよい失敗。unsure なら、届いたかもしれない。status は、Muse が断ったときの番号"""

    def __init__(self, text, unsure=False, status=None):
        super().__init__(text)
        self.unsure = unsure
        self.status = status


def check_wav(data):
    try:
        with wave.open(io.BytesIO(data)) as w:
            shape = (w.getnchannels(), w.getsampwidth(), w.getframerate())
            frames = w.getnframes()
    except (wave.Error, EOFError):
        raise Problem("録音の形が読めません") from None
    if shape != (1, 2, 16000) or not 0 < frames <= MAX_SECONDS * 16000:
        raise Problem("録音の形か長さが合いません")


@contextlib.asynccontextmanager
async def muse_session():
    """ペアリングの情報でつないだ LinkSession。デバイスとして登録しないので、musegadget のつながりは切れない"""
    from musegadget import __version__, config, identity, muse_api, server_hosts
    from musegadget.link_client import DeviceDescription, LinkSession
    from musegadget.service import select_vm

    state, pairing = config.pairing_state()
    if state != config.VALID or not pairing.get("access_token"):
        raise Problem("Muse とペアリングされていません")
    node_id = identity.load_or_create().paired_node_id(pairing)
    if node_id is None:
        raise Problem("ペアリングの情報が古い形です。musegadget pair --force でやり直してください")
    vms, status = await asyncio.to_thread(
        muse_api.fetch_vms_with_status, pairing["access_token"], muse_api.api_root(pairing.get("api_url_v2", "")))
    if status == 401:
        raise Problem("鍵の更新待ちです。少し待ってから、もう一度話してください")
    vm = select_vm(vms or [], pairing.get("preferred_vm_id")) if status == 200 else None
    if vm is None or not muse_api.vm_session_id(vm):
        raise Problem("Muse が見つかりません")
    owner = config.pairing_owner(pairing)
    session = LinkSession(
        noise_host=server_hosts.noise_host(pairing.get("noise_host")),
        vm_id=muse_api.vm_session_id(vm), vm_auth_token=vm["vm_auth_token"],
        register_device=False,
        device=DeviceDescription(node_id, "SKJAR voice", __version__, {}),
        run_command=lambda *unused: {"ok": False, "error": "unsupported command"},
        owner_guard=lambda: config.pairing_is(owner))
    stop = asyncio.Event()
    link = asyncio.ensure_future(session.run(stop))
    try:
        await session.wait_transport_ready()
        yield session
    finally:
        stop.set()
        await asyncio.wait({link}, timeout=3)
        link.cancel()
        await asyncio.gather(link, return_exceptions=True)


async def read_recording(reader):
    """(届いた WAV, サイドチャットの ID)。会話を読む頼みなら、WAV の代わりに件数（int）。何も送らずに閉じられたら None"""
    line = await reader.readline()
    if not line:
        return None
    try:
        request = json.loads(line)
        chat = request.get("session_id")
        if chat is not None and not (isinstance(chat, str) and SESSION_ID.fullmatch(chat)):
            raise Problem("会話の ID が読めません")
        if request.get("op") == "history":
            limit = request.get("limit")
            if type(limit) is not int or not 0 < limit <= HISTORY_MAX:
                raise Problem("件数が合いません")
            return limit, chat
        size = request["wav_bytes"]
    except (ValueError, KeyError, TypeError, AttributeError):
        raise Problem("録音の長さが読めません") from None
    if type(size) is not int or not 0 < size <= MAX_WAV:
        raise Problem("録音が長すぎます")
    data = await reader.readexactly(size)
    check_wav(data)
    return data, chat


async def connected(ready):
    try:
        return await asyncio.wait_for(asyncio.shield(ready), CONNECT_S)
    except Problem:
        raise
    except Exception as exc:
        print("muse voice: connect: " + type(exc).__name__, file=sys.stderr)
        raise Problem("Muse につながりませんでした") from None


def note_fields(found, events):
    """返事の項目の名前と型だけを記録に残す（中身は出さない）。続きから読む指定があるかを、実機で確かめるため"""
    first = events[0] if events and isinstance(events[0], dict) else {}
    for name, fields in (("result", found), ("event", first)):
        print("muse voice: history %s: %s" % (name, ", ".join(
            "%s=%s" % (ascii(str(k))[1:-1][:40], type(v).__name__) for k, v in list(fields.items())[:40])), file=sys.stderr)


async def history(ready, wanted, chat=None):
    session = await connected(ready)
    for limit in (wanted, *HISTORY_LESS) if wanted <= 40 else (wanted,):
        try:
            result = await session.request("GET", "/chat/history?limit=%d" % limit + ("&session_id=" + chat if chat else ""),
                                           headers=session._http_headers())
        except Exception as exc:
            print("muse voice: history: " + type(exc).__name__, file=sys.stderr)
            continue
        if not result.get("ok"):
            raise Problem("過去の会話を読めませんでした（%s）" % result.get("status"), status=result.get("status"))
        body = result.get("response")
        found = body.get("result") if isinstance(body, dict) else None
        events = found.get("chat_events") if isinstance(found, dict) else None
        if not isinstance(events, list):
            raise Problem("過去の会話の形が読めません")
        note_fields(found, events)
        return {"ok": True, "events": events, "more": found.get("has_more") is not False,
                "session_id": found.get("session_id")}
    raise Problem("過去の会話を読めませんでした")


async def send(ready, data, chat=None):
    """つながるのを待って送る"""
    session = await connected(ready)
    try:
        result = await session.send_voice(data, chat, output_modality="text")
    except Exception as exc:
        print("muse voice: send: " + type(exc).__name__, file=sys.stderr)
        raise Problem("届いたかどうか分かりません", unsure=True) from None
    if not result.get("ok"):
        raise Problem("Muse が受け取りませんでした（%s）" % result.get("status"), status=result.get("status"))
    return result


async def serve_one(reader, writer, open_session=muse_session):
    ready, release = asyncio.get_running_loop().create_future(), asyncio.Event()

    async def hold():
        # 話している間につないでおく
        try:
            async with open_session() as session:
                ready.set_result(session)
                await release.wait()
        except Exception as exc:
            if not ready.done():
                ready.set_exception(exc)

    holder = asyncio.ensure_future(hold())
    try:
        try:
            asked = await asyncio.wait_for(read_recording(reader), WAIT_S)
            if asked is None:
                return
            reply = await (history if isinstance(asked[0], int) else send)(ready, *asked)
        except Problem as exc:
            reply = {"ok": False, "error": str(exc), "unsure": exc.unsure, "status": exc.status}
        except (asyncio.IncompleteReadError, asyncio.TimeoutError, OSError):
            return
        except ValueError:      # 1 行目が長すぎる
            reply = {"ok": False, "error": "録音の長さが読めません", "unsure": False}
        writer.write(json.dumps(reply, ensure_ascii=False).encode("utf-8", "replace") + b"\n")
        with contextlib.suppress(OSError):
            await writer.drain()
    finally:
        release.set()
        if not ready.done():
            holder.cancel()
        await asyncio.gather(holder, return_exceptions=True)
        if ready.done() and not ready.cancelled():
            ready.exception()       # 使わなかった失敗を、警告にしない
        writer.close()


async def main():
    reader, writer = await asyncio.open_unix_connection(sock=socket.socket(fileno=0))
    await serve_one(reader, writer)


if __name__ == "__main__":
    asyncio.run(main())
