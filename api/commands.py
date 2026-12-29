"""Authenticated routes for the collector's local SOCK_SEQPACKET protocol."""

import io
import os
import socket
import wave

from fastapi import APIRouter, HTTPException, Response
from pydantic import BaseModel, ConfigDict, Field, model_validator

router = APIRouter(prefix="/api/v1")
SOCKET = os.getenv("EXOMONITOR_SOCKET", "/run/exomonitor/control.sock")
ERRORS = {404: "No recording", 409: "Busy or stale settings revision",
          422: "Invalid command", 429: "Wait before another device command",
          503: "Collector, storage or device unavailable"}


def request(command):
    try:
        with socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET) as connection:
            connection.settimeout(2)
            connection.connect(SOCKET)
            connection.sendall(command.encode("ascii"))
            message, fds, _, _ = socket.recv_fds(connection, 512, 1)
        code, _, result = message.decode("ascii").partition(" ")
        if code != "200":
            status = int(code)
            raise HTTPException(status, ERRORS.get(status, "Collector error"))
        if command == "AUDIO":
            with os.fdopen(fds[0], "rb") as source:
                pcm = source.read(60 * 48000 * 2 + 1)
            if not 0 < len(pcm) <= 60 * 48000 * 2:
                raise HTTPException(503, "Incomplete recording")
            return pcm
        return result
    except (OSError, ValueError, IndexError, AttributeError) as error:
        raise HTTPException(503, "Collector unavailable") from error


class Settings(BaseModel):
    model_config = ConfigDict(extra="forbid", strict=True, allow_inf_nan=False)
    revision: int = Field(ge=0, lt=2**63 - 1)
    snapshot_s: int = Field(ge=1, le=300)
    history_days: int = Field(ge=1, le=90)
    event_days: int = Field(ge=1, le=365)
    high_enabled: bool
    high_c: float = Field(ge=-40, le=125)
    clear_c: float = Field(ge=-40, le=125)
    hold_s: int = Field(ge=1, le=86400)
    audible: bool

    @model_validator(mode="after")
    def hysteresis(self):
        if self.clear_c >= self.high_c:
            raise ValueError("clear_c must be below high_c")
        return self


def settings_reply(command):
    fields = request(command).split()
    return Settings.model_validate_strings(dict(zip(Settings.model_fields, fields, strict=True)))


@router.get("/settings")
def settings() -> Settings:
    return settings_reply("GET")


@router.put("/settings")
def update(values: Settings) -> Settings:
    fields = [str(int(v)) if isinstance(v, bool) else str(v) for v in values.model_dump().values()]
    return settings_reply("PUT " + " ".join(fields))


@router.post("/device/blink")
def blink():
    return {"status": request("BLINK")}


@router.post("/device/beep")
def beep():
    return {"status": request("BEEP")}


class Recording(BaseModel):
    model_config = ConfigDict(extra="forbid", strict=True)
    seconds: int = Field(default=10, ge=1, le=60)


@router.post("/recording", status_code=202)
def record(options: Recording):
    return {"status": request(f"RECORD {options.seconds}"), "seconds": options.seconds}


@router.get("/recording")
def status():
    state, seconds = request("STATUS").split()
    return {"status": state, "expires_in_s": int(seconds) if state == "ready" else None,
            "duration_s": int(seconds) if state == "recording" else None}


@router.get("/recording.wav")
def audio(download: bool = False):
    pcm = request("AUDIO")
    data = io.BytesIO()
    with wave.open(data, "wb") as wav:
        wav.setparams((1, 2, 48000, 0, "NONE", ""))
        wav.writeframes(pcm)
    disposition = "attachment" if download else "inline"
    return Response(data.getvalue(), media_type="audio/wav",
                    headers={"Content-Disposition": disposition + '; filename="recording.wav"'})


@router.delete("/recording")
def delete():
    return {"status": request("DELETE")}
