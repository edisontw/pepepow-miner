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


def _reject_json_constant(value: str) -> None:
    raise ProtocolError(f"invalid JSON constant: {value}")


def encode_frame(message: dict[str, Any]) -> bytes:
    if not isinstance(message, dict):
        raise ProtocolError("frame payload must be a JSON object")
    version = message.get("protocol_version")
    if isinstance(version, bool) or not isinstance(version, int) or version != PROTOCOL_VERSION:
        raise ProtocolError("unsupported protocol version")
    try:
        encoder = json.JSONEncoder(
            ensure_ascii=False,
            separators=(",", ":"),
            allow_nan=False,
        ).iterencode(message)
        chunks: list[bytes] = []
        body_size = 0
        for text in encoder:
            if len(text) > MAX_FRAME_BYTES:
                raise ProtocolError("frame size is outside the permitted bound")
            chunk = text.encode("utf-8")
            body_size += len(chunk)
            if body_size > MAX_FRAME_BYTES:
                raise ProtocolError("frame size is outside the permitted bound")
            chunks.append(chunk)
        body = b"".join(chunks)
    except ProtocolError:
        raise
    except (TypeError, ValueError, UnicodeError) as exc:
        raise ProtocolError("frame payload is not JSON encodable") from exc
    if not body or len(body) > MAX_FRAME_BYTES:
        raise ProtocolError("frame size is outside the permitted bound")
    return _HEADER.pack(len(body)) + body


def write_frame(stream: BinaryIO, message: dict[str, Any]) -> int:
    """Write one complete frame even when the underlying pipe accepts partial writes."""
    frame = memoryview(encode_frame(message))
    total = len(frame)
    while frame:
        written = stream.write(frame)
        if (
            not isinstance(written, int)
            or isinstance(written, bool)
            or written <= 0
            or written > len(frame)
        ):
            raise ProtocolError("frame write made no progress")
        frame = frame[written:]
    flush = getattr(stream, "flush", None)
    if callable(flush):
        flush()
    return total


def _read_exact(stream: BinaryIO, count: int) -> bytes:
    chunks: list[bytes] = []
    remaining = count
    while remaining:
        chunk = stream.read(remaining)
        if not chunk:
            raise ProtocolError("truncated frame")
        if len(chunk) > remaining:
            raise ProtocolError("stream returned more bytes than requested")
        chunks.append(chunk)
        remaining -= len(chunk)
    return b"".join(chunks)


def read_frame(stream: BinaryIO) -> dict[str, Any] | None:
    first_byte = stream.read(1)
    if first_byte == b"":
        return None
    if len(first_byte) != 1:
        raise ProtocolError("stream returned more bytes than requested")
    prefix = first_byte + _read_exact(stream, _HEADER.size - 1)
    (size,) = _HEADER.unpack(prefix)
    if size == 0 or size > MAX_FRAME_BYTES:
        raise ProtocolError("frame size is outside the permitted bound")
    body = _read_exact(stream, size)
    try:
        message = json.loads(
            body.decode("utf-8", errors="strict"),
            object_pairs_hook=_pairs_no_duplicates,
            parse_constant=_reject_json_constant,
        )
    except (ValueError, RecursionError) as exc:
        raise ProtocolError("frame body is not valid bounded UTF-8 JSON") from exc
    if not isinstance(message, dict):
        raise ProtocolError("frame payload must be a JSON object")
    version = message.get("protocol_version")
    if isinstance(version, bool) or not isinstance(version, int) or version != PROTOCOL_VERSION:
        raise ProtocolError("unsupported protocol version")
    return message
