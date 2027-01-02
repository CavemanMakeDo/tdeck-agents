# Security

## Reporting a problem

Please report security problems **privately** through
[GitHub's private vulnerability reporting](https://github.com/CavemanMakeDo/tdeck-agents/security/advisories/new),
not in public issues. You'll get a reply as soon as the maintainer can look at it.

## How tdeck-agents is meant to be run

- The relay speaks **plain HTTP and belongs on your home or lab network**. Don't expose it to the
  internet or port-forward it. For remote use, put it behind a VPN (WireGuard, Tailscale) rather than
  opening a port.
- Each deck gets its own token when you approve its pairing code. Tokens and the admin token live in the
  relay's state directory (`~/.local/share/tdeck-agents`, mode `0700`). Unpair a lost deck with
  `tdeck-agents revoke <name>`.
- The admin API (pairing, devices, revoke) only answers on the relay machine itself (loopback) with the
  admin token.
- Pairing codes last 10 minutes, work once, and at most three can be pending at a time.
- API keys for your backends belong in environment variables (`api_key_env`), not the config file. The
  deck never sees them.
- The deck stores your Wi-Fi password and its token in its own flash (NVS). Anyone with the device and a
  USB cable can read them, so treat a lost deck like a lost key: revoke it.
- The optional lock screen stops someone who picks the deck up from using it. It is not encryption: the
  flash can still be read or erased over USB. The PIN itself is stored only as a salted PBKDF2 hash, but
  a short PIN can be guessed from a copy of the flash, so don't reuse one that matters.
