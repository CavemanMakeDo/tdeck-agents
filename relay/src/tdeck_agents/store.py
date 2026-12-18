"""Relay state: message history, conversations, paired devices and pairing codes."""

from __future__ import annotations

import json
import os
import secrets
import threading
import time
from pathlib import Path

PAIR_TTL = 600  # a pairing code is good for 10 minutes
MAX_PENDING = 3
KEEP_EVENTS = 2000


def _write_private(path: Path, data: str):
    tmp = path.with_suffix(path.suffix + ".tmp")
    fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w") as f:
        f.write(data)
    os.replace(tmp, path)


class Store:
    def __init__(self, state_dir: Path):
        self.dir = Path(state_dir)
        (self.dir / "audio").mkdir(parents=True, exist_ok=True)
        os.chmod(self.dir, 0o700)
        self.cond = threading.Condition()
        self.events_path = self.dir / "history.jsonl"
        self.events = []
        if self.events_path.exists():
            with open(self.events_path) as f:
                self.events = [json.loads(line) for line in f if line.strip()][-KEEP_EVENTS:]
        self.seq = self.events[-1]["seq"] if self.events else 0
        self.convs = self._load("conversations.json", {})
        self.devices = self._load("devices.json", {})
        self.pending = {}  # pair_id -> {code, device, expires, token}
        self.admin_token = self._admin_token()

    # ---------------------------------------------------------------- files
    def _load(self, name, default):
        try:
            return json.loads((self.dir / name).read_text())
        except (OSError, ValueError):
            return default

    def _save(self, name, obj):
        _write_private(self.dir / name, json.dumps(obj, indent=1))

    def _admin_token(self):
        p = self.dir / "admin-token"
        if p.exists():
            return p.read_text().strip()
        tok = secrets.token_urlsafe(32)
        _write_private(p, tok + "\n")
        return tok

    # ---------------------------------------------------------------- events
    def add(self, agent, role, text, ref=None):
        with self.cond:
            self.seq += 1
            ev = {"seq": self.seq, "ts": int(time.time()), "agent": agent, "role": role, "text": text}
            if ref is not None:
                ev["ref"] = ref
            self.events.append(ev)
            self.events = self.events[-KEEP_EVENTS:]
            with open(self.events_path, "a") as f:
                f.write(json.dumps(ev) + "\n")
            self.cond.notify_all()
            return ev

    def since(self, seq, wait):
        end = time.time() + wait
        with self.cond:
            while True:
                out = [e for e in self.events if e["seq"] > seq]
                left = end - time.time()
                if out or left <= 0:
                    return out, self.seq
                self.cond.wait(left)

    def history(self, agent=None, n=30):
        with self.cond:
            evs = [e for e in self.events if e["role"] != "audio" and (not agent or e["agent"] == agent)]
            return evs[-n:], self.seq

    # ---------------------------------------------------------------- conversations
    def conversation(self, agent, fresh=False, idle=6 * 3600):
        """-> (session id, messages) for an agent; a new one after `idle` seconds or on request."""
        with self.cond:
            c = self.convs.get(agent)
            if fresh or not c or time.time() - c["last"] > idle:
                c = {"session": f"tdeck-{agent}-{secrets.token_hex(4)}", "messages": [], "last": time.time()}
                self.convs[agent] = c
                self._save("conversations.json", self.convs)
            return c["session"], list(c["messages"])

    def remember(self, agent, user_text, reply, keep=40):
        with self.cond:
            c = self.convs[agent]
            c["messages"] = (
                c["messages"] + [{"role": "user", "content": user_text}, {"role": "assistant", "content": reply}]
            )[-keep:]
            c["last"] = time.time()
            self._save("conversations.json", self.convs)

    # ---------------------------------------------------------------- devices and pairing
    def device_for(self, token):
        for dev_id, d in self.devices.items():
            if secrets.compare_digest(d["token"].encode(), token.encode()):
                return dev_id
        return None

    def start_pairing(self, device):
        now = time.time()
        with self.cond:
            self.pending = {k: v for k, v in self.pending.items() if v["expires"] > now}
            if len(self.pending) >= MAX_PENDING:
                return None
            pair_id = secrets.token_urlsafe(16)
            code = f"{secrets.randbelow(1000000):06d}"
            self.pending[pair_id] = {
                "code": code,
                "device": device[:40] or "t-deck",
                "expires": now + PAIR_TTL,
                "token": None,
            }
            return pair_id, code

    def approve(self, code, name=""):
        now = time.time()
        with self.cond:
            for p in self.pending.values():
                if p["expires"] > now and p["token"] is None and secrets.compare_digest(p["code"], code):
                    dev_id = name or p["device"]
                    base, i = dev_id, 2
                    while dev_id in self.devices:
                        dev_id, i = f"{base}-{i}", i + 1
                    p["token"] = secrets.token_urlsafe(32)
                    self.devices[dev_id] = {"token": p["token"], "paired": int(now)}
                    self._save("devices.json", self.devices)
                    return dev_id
            return None

    def pairing_status(self, pair_id):
        with self.cond:
            p = self.pending.get(pair_id)
            if not p or p["expires"] < time.time():
                return {"status": "expired"}
            if p["token"]:
                token = p["token"]
                del self.pending[pair_id]  # the token is handed over exactly once
                return {"status": "approved", "token": token}
            return {"status": "pending"}

    def revoke(self, dev_id):
        with self.cond:
            if self.devices.pop(dev_id, None) is None:
                return False
            self._save("devices.json", self.devices)
            return True
