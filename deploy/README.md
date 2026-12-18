# Deploying the relay

- **pipx + systemd user service** (simplest): `pipx install "tdeck-agents[all]"`, `tdeck-agents setup`,
  `tdeck-agents service`.
- **Docker Compose**: `docker compose -f deploy/docker-compose.yml up -d` with `config/config.yaml`
  next to it (set `state_dir: /data`). Host networking keeps mDNS discovery working.

The relay is plain HTTP for your LAN: see [SECURITY.md](../SECURITY.md).
