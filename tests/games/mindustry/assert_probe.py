import json
import re
import sys
from pathlib import Path


def inspect(path, action):
    text = re.sub(r"\x1b\[[0-9;]*m", "", Path(path).read_text())
    states = [line for line in text.splitlines() if "CORPA_STATE " in line]
    wall_seen = False
    removed = False
    for line in states:
        if "tile=copper-wall" in line:
            wall_seen = True
        if wall_seen and "tile=air" in line:
            removed = True
    result = {
        "twoPlayers": any("players=2" in line and "CorpaQA_A" in line and "CorpaQA_B" in line for line in states),
        "wallObserved": wall_seen,
        "removalObserved": removed,
        "actionRequested": action in text,
    }
    if not all(result.values()):
        raise SystemExit(f"Game probe failed for {path}: {result}")
    return result


if len(sys.argv) != 3:
    raise SystemExit("Usage: python assert_probe.py client-A.log client-B.log")
print(json.dumps({
    "A": inspect(sys.argv[1], "CORPA_BUILD_REQUEST"),
    "B": inspect(sys.argv[2], "CORPA_REMOVE_REQUEST"),
}, indent=2))
