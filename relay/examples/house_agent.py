"""An example tdeck-agents agent written in plain Python (chat.handler).

Point an agent at it in config.yaml:

    agents:
      - name: House
        color: "#FBBF24"
        chat: { handler: "~/.config/tdeck-agents/house_agent.py:reply" }

reply(message, context) gets what you typed or said, plus a context dict:
    agent, name, session, system_prompt, history ([{"role", "content"}, ...], oldest first)
and returns the text to show (and speak). Raise an exception and the deck shows the error.

This one answers "what time is it", reads Home Assistant sensors if you give it a token, and
otherwise says what it can do. Standard library only, on purpose: whatever you import has to be
installed in the relay's environment.
"""

import json
import os
import time
import urllib.request

HA_URL = os.environ.get("HA_URL", "")  # e.g. http://homeassistant.local:8123
HA_TOKEN = os.environ.get("HA_TOKEN", "")  # a long-lived access token; keep it in the environment


def ha_state(entity_id: str) -> str:
    req = urllib.request.Request(f"{HA_URL}/api/states/{entity_id}", headers={"Authorization": f"Bearer {HA_TOKEN}"})
    with urllib.request.urlopen(req, timeout=10) as r:
        doc = json.loads(r.read())
    unit = doc.get("attributes", {}).get("unit_of_measurement", "")
    return f"{doc['state']}{unit}"


def reply(message: str, context: dict) -> str:
    text = message.lower().strip()
    if "time" in text:
        return time.strftime("It's %-I:%M %p.")
    if text.startswith("sensor ") and HA_URL and HA_TOKEN:
        entity = text.split(" ", 1)[1].strip().replace(" ", "_")
        return f"{entity} is {ha_state(entity if '.' in entity else 'sensor.' + entity)}."
    return f"Hi, I'm {context['name']}. Ask me the time, or 'sensor outdoor temperature' once HA_URL and HA_TOKEN are set."
