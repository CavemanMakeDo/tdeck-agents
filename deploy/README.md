# Deploying the relay

- **pipx + systemd user service** (simplest): `pipx install "tdeck-agents[all]"`, `tdeck-agents setup`,
  `tdeck-agents service`.
- **Docker**: from the repo root, put `config.yaml` in `deploy/config/` with `state_dir: /data`:
  ```sh
  docker run -d --name tdeck-agents --network host \
    -v "$PWD/deploy/config:/config" -v tdeck-agents-data:/data \
    ghcr.io/cavemanmakedo/tdeck-agents:latest
  # or: docker compose -f deploy/docker-compose.yml up -d
  ```
  Host networking is needed for mDNS discovery.

The relay is plain HTTP for your LAN: see [SECURITY.md](../SECURITY.md).
