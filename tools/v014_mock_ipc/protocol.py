"""Bounded versioned JSON framing for the GPU-free persistent-engine prototype."""

from __future__ import annotations

import json
import struct
from typing import Any, BinaryIO

PROTOCOL_VERSION = 1
MAX_FRAME_BYTES = 1_048_576
_HEADER = struct.Struct(">I")


class ProtocolError(ValueError):
    """Invalid, truncated, unsupported, or oversized protocol input."""


def _pairs_no_duplicates(pairs: list[tuple[str, Any]]) -> dict[str, Any]:
    result: dict[str, Any] = {}
    for key, value in pairs:
        if key in result:
            raise ProtocolError(f"duplicate JSON field: {key}")
        result[key] = value
    return result


def encode_frame(message: dict[str, Any]) -> bytes:
    if not isinstance(message, dict):
        raise ProtocolError("frame payload must be a JSON object")
    if message.get("protocol_version") != PROTOCOL_VERSION:
        raise ProtocolError("unsupported protocol version")
    try:
        body = json.dumps(message, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
    except (TypeError, ValueError, UnicodeError) as exc:
        raise ProtocolError("frame payload is not JSON encodable") from exc
    if not body or len(body) > MAX_FRAME_BYTES:
        raise ProtocolError("frame size is outside the permitted bound")
    return _HEADER.pack(len(body)) + body


def _read_exact(stream: BinaryIO, count: int) -> bytes:
    chunks: list[bytes] = []
    remaining = count
    while remaining:
        chunk = stream.read(remaining)
        if not chunk:
            raise ProtocolError("truncated frame")
        chunks.append(chunk)
        remaining -= len(chunk)
    return b"".join(chunks)


def read_frame(stream: BinaryIO) -> dict[str, Any] | None:
    first_byte = stream.read(1)
    if first_byte == b"":
        return None
    prefix = first_byte + _read_exact(stream, _HEADER.size - 1)
    (size,) = _HEADER.unpack(prefix)
    if size == 0 or size > MAX_FRAME_BYTES:
        raise ProtocolError("frame size is outside the permitted bound")
    body = _read_exact(stream, size)
    try:
        message = json.loads(body.decode("utf-8", errors="strict"), object_pairs_hook=_pairs_no_duplicates)
    except (UnicodeError, json.JSONDecodeError, RecursionError) as exc:
        raise ProtocolError("frame body is not valid bounded UTF-8 JSON") from exc
    if not isinstance(message, dict):
        raise ProtocolError("frame payload must be a JSON object")
    if message.get("protocol_version") != PROTOCOL_VERSION:
        raise ProtocolError("unsupported protocol version")
    return message
