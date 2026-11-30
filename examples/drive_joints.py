"""Drive the Anishape robot from a script over the local WebSocket API.

    pip install websocket-client
    python examples/drive_joints.py

Start Anishape first. The default scene has joints named "link1" and "link2".
Messages are plain JSON; any language with a WebSocket client works.
"""
import json
import math
import time

from websocket import create_connection

ws = create_connection("ws://127.0.0.1:9477")
t0 = time.time()
try:
    while True:
        t = time.time() - t0
        ws.send(json.dumps({"t": "joints", "values": {"link1": math.sin(t), "link2": 0.8 * math.sin(2 * t)}}))
        time.sleep(1 / 60)
except KeyboardInterrupt:
    pass
finally:
    ws.close()
