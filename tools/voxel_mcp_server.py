#!/usr/bin/env python3
"""
Zero-dependency Model Context Protocol (MCP 2024-11-05) stdio server for the C++20 Voxel Engine.

Connects to the live game's localhost TCP JSON bridge (127.0.0.1:25580 by default,
override with VOXEL_MCP_PORT) and also provides offline tools for listing blocks
and reading/writing `.vschem` schematic files in `schematics/`.
"""

from __future__ import annotations

import json
import os
import re
import socket
import sys
from pathlib import Path
from typing import Any

PROTOCOL_VERSION = "2024-11-05"
SERVER_INFO = {"name": "voxel-engine-mcp", "version": "1.0.0"}

REPO_ROOT = Path(__file__).resolve().parent.parent
SCHEMATICS_DIR = REPO_ROOT / "schematics"
MCP_HOST = os.environ.get("VOXEL_MCP_HOST", "127.0.0.1")
MCP_PORT = int(os.environ.get("VOXEL_MCP_PORT", "25580"))

BLOCKS: list[dict[str, Any]] = [
    {"id": 0, "name": "AIR"},
    {"id": 1, "name": "GRASS"},
    {"id": 2, "name": "DIRT"},
    {"id": 3, "name": "SUBSOIL"},
    {"id": 4, "name": "GRAVEL"},
    {"id": 5, "name": "SAND"},
    {"id": 6, "name": "STONE"},
    {"id": 7, "name": "DEEP STONE"},
    {"id": 8, "name": "SNOW"},
    {"id": 9, "name": "CLAY"},
    {"id": 10, "name": "PODZOL"},
    {"id": 11, "name": "FOREST LITTER"},
    {"id": 12, "name": "MUD"},
    {"id": 13, "name": "DRY DIRT"},
    {"id": 14, "name": "RED SAND"},
    {"id": 15, "name": "SANDSTONE"},
    {"id": 16, "name": "RED SANDSTONE"},
    {"id": 17, "name": "TERRACOTTA"},
    {"id": 18, "name": "LIMESTONE"},
    {"id": 19, "name": "MOSSY STONE"},
    {"id": 20, "name": "ICE"},
    {"id": 21, "name": "OAK LOG"},
    {"id": 22, "name": "PINE LOG"},
    {"id": 23, "name": "BIRCH LOG"},
    {"id": 24, "name": "OAK LEAVES"},
    {"id": 25, "name": "PINE LEAVES"},
    {"id": 26, "name": "AUTUMN LEAVES"},
    {"id": 27, "name": "GRANITE"},
    {"id": 28, "name": "BASALT"},
    {"id": 29, "name": "OCHRE TERRACOTTA"},
    {"id": 30, "name": "HEATHER MOOR"},
    {"id": 31, "name": "STONE BRICK"},
    {"id": 32, "name": "CRACKED STONE BRICK"},
    {"id": 33, "name": "FARMLAND"},
    {"id": 34, "name": "OAK PLANKS"},
    {"id": 35, "name": "PINE PLANKS"},
    {"id": 36, "name": "MAPLE LOG"},
    {"id": 37, "name": "SAKURA LOG"},
    {"id": 38, "name": "ACACIA LOG"},
    {"id": 39, "name": "WILLOW LOG"},
    {"id": 40, "name": "REDWOOD LOG"},
    {"id": 41, "name": "CYPRESS LOG"},
    {"id": 42, "name": "DEADWOOD LOG"},
    {"id": 43, "name": "SCAFFOLD"},
]


def _norm(s: str) -> str:
    return re.sub(r"[^A-Z0-9]", "", s.upper())


BLOCK_LOOKUP: dict[str, int] = {_norm(b["name"]): b["id"] for b in BLOCKS}


def resolve_block_raw_id(block: Any, shape: str | None = None) -> int:
    if isinstance(block, int):
        base = block
    elif isinstance(block, str):
        key = _norm(block)
        if key.isdigit():
            base = int(key)
        elif key in BLOCK_LOOKUP:
            base = BLOCK_LOOKUP[key]
        else:
            raise ValueError(f"Unknown block name: {block!r}")
    else:
        raise ValueError(f"Invalid block specifier: {block!r}")

    if base < 0 or base > 43:
        raise ValueError(f"Block id out of range [0..43]: {base}")
    if base == 0:
        return 0

    sh = _norm(shape or "full")
    if sh in ("BOTTOMSLAB", "SLAB", "BOTTOM"):
        return base | 0x80
    if sh in ("TOPSLAB", "TOP"):
        return base | 0x80 | 0x40
    return base


def send_game_command(cmd: str, args: dict[str, Any]) -> dict[str, Any]:
    payload = {"cmd": cmd}
    payload.update(args)
    raw = (json.dumps(payload, separators=(",", ":")) + "\n").encode("utf-8")

    try:
        with socket.create_connection((MCP_HOST, MCP_PORT), timeout=4.5) as sock:
            sock.settimeout(4.5)
            sock.sendall(raw)
            chunks: list[bytes] = []
            while True:
                data = sock.recv(65536)
                if not data:
                    break
                chunks.append(data)
                if b"\n" in data:
                    break
    except OSError as exc:
        return {
            "ok": False,
            "error": (
                f"Could not connect to running Voxel Engine on {MCP_HOST}:{MCP_PORT} ({exc}). "
                "Please start voxel.exe first."
            ),
        }

    line = b"".join(chunks).decode("utf-8", errors="replace").splitlines()
    if not line:
        return {"ok": False, "error": "Empty response from Voxel Engine"}
    try:
        return json.loads(line[0])
    except json.JSONDecodeError as exc:
        return {"ok": False, "error": f"Invalid JSON from Voxel Engine: {exc}"}


def tool_list_blocks(_args: dict[str, Any]) -> dict[str, Any]:
    return {
        "ok": True,
        "result": {
            "blocks": BLOCKS,
            "shapes": ["full", "bottom_slab", "top_slab"],
        },
    }


def tool_list_schematics(_args: dict[str, Any]) -> dict[str, Any]:
    items: list[dict[str, Any]] = []
    if SCHEMATICS_DIR.is_dir():
        for path in sorted(SCHEMATICS_DIR.glob("*.vschem")):
            info: dict[str, Any] = {"name": path.stem, "file": path.name}
            try:
                with path.open("r", encoding="utf-8") as f:
                    header = f.readline().strip().split()
                if len(header) >= 6 and header[0] == "VSCHEM":
                    info["sizeX"] = int(header[2])
                    info["sizeY"] = int(header[3])
                    info["sizeZ"] = int(header[4])
                    info["voxels"] = int(header[5])
            except OSError:
                pass
            items.append(info)
    return {"ok": True, "result": {"directory": str(SCHEMATICS_DIR), "schematics": items}}


def tool_create_schematic(args: dict[str, Any]) -> dict[str, Any]:
    name = str(args.get("name", "")).strip()
    if not name:
        return {"ok": False, "error": "Missing schematic 'name'"}
    safe = re.sub(r"[^A-Za-z0-9_-]", "_", name)
    raw_voxels = args.get("voxels")
    if not isinstance(raw_voxels, list) or not raw_voxels:
        return {"ok": False, "error": "'voxels' must be a non-empty list of {x, y, z, block, shape?}"}

    parsed: list[tuple[int, int, int, int]] = []
    for v in raw_voxels:
        if not isinstance(v, dict):
            return {"ok": False, "error": "Each voxel entry must be an object"}
        x = int(v["x"])
        y = int(v["y"])
        z = int(v["z"])
        raw_id = resolve_block_raw_id(v["block"], v.get("shape"))
        if raw_id != 0:
            parsed.append((x, y, z, raw_id))

    if not parsed:
        return {"ok": False, "error": "No solid voxels provided"}

    min_x = min(v[0] for v in parsed)
    min_y = min(v[1] for v in parsed)
    min_z = min(v[2] for v in parsed)
    max_x = max(v[0] for v in parsed)
    max_y = max(v[1] for v in parsed)
    max_z = max(v[2] for v in parsed)
    sx, sy, sz = max_x - min_x + 1, max_y - min_y + 1, max_z - min_z + 1

    SCHEMATICS_DIR.mkdir(parents=True, exist_ok=True)
    dst = SCHEMATICS_DIR / f"{safe}.vschem"
    with dst.open("w", encoding="utf-8", newline="\n") as f:
        f.write(f"VSCHEM 1 {sx} {sy} {sz} {len(parsed)}\n")
        for x, y, z, raw_id in parsed:
            f.write(f"{x - min_x} {y - min_y} {z - min_z} {raw_id}\n")

    return {
        "ok": True,
        "result": {
            "name": safe,
            "path": str(dst),
            "sizeX": sx,
            "sizeY": sy,
            "sizeZ": sz,
            "voxels": len(parsed),
        },
    }


TOOLS: list[dict[str, Any]] = [
    {
        "name": "list_blocks",
        "description": "List all 31 Voxel Engine block IDs, names, and supported slab shapes (works offline).",
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "list_schematics",
        "description": "List all saved .vschem schematic files in the project's schematics/ folder (works offline).",
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "create_schematic",
        "description": (
            "Create and save a .vschem schematic file directly from a list of voxels "
            "(works offline; can then be pasted in-game via paste_schematic or [F7])."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "name": {"type": "string", "description": "Schematic filename (without .vschem)"},
                "voxels": {
                    "type": "array",
                    "description": "List of voxels to include",
                    "items": {
                        "type": "object",
                        "properties": {
                            "x": {"type": "integer"},
                            "y": {"type": "integer"},
                            "z": {"type": "integer"},
                            "block": {"type": "string", "description": "Block name (e.g. STONE, OAK_LOG) or ID"},
                            "shape": {"type": "string", "enum": ["full", "bottom_slab", "top_slab"]},
                        },
                        "required": ["x", "y", "z", "block"],
                    },
                },
            },
            "required": ["name", "voxels"],
        },
    },
    {
        "name": "get_game_state",
        "description": "Read live Voxel Engine state: menu/playing mode, player position/orientation, biome, weather, wind, temperature, FPS/CPU/GPU/RAM/VRAM.",
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "start_world",
        "description": "Start loading a world from Main Menu or switch modes: 'play', 'flatland', or 'schematic'.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "mode": {"type": "string", "enum": ["play", "flatland", "schematic"], "default": "play"},
            },
        },
    },
    {
        "name": "teleport_player",
        "description": "Teleport the player to (x, y, z) and optionally set yaw, pitch, and fly_mode.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "x": {"type": "number"},
                "y": {"type": "number"},
                "z": {"type": "number"},
                "yaw": {"type": "number"},
                "pitch": {"type": "number"},
                "fly_mode": {"type": "boolean"},
            },
            "required": ["x", "y", "z"],
        },
    },
    {
        "name": "set_time",
        "description": "Control the sky time of day (0.0=06:00 sunrise, 0.25=12:00 noon, 0.5=18:00 sunset, 0.75=00:00 midnight) or pause the cycle.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "time_of_day": {"type": "number", "minimum": 0.0, "maximum": 1.0},
                "toggle_day_night": {"type": "boolean"},
                "paused": {"type": "boolean"},
            },
        },
    },
    {
        "name": "get_block",
        "description": "Read the block ID, name, and slab shape at integer world coordinate (x, y, z).",
        "inputSchema": {
            "type": "object",
            "properties": {
                "x": {"type": "integer"},
                "y": {"type": "integer"},
                "z": {"type": "integer"},
            },
            "required": ["x", "y", "z"],
        },
    },
    {
        "name": "set_block",
        "description": "Place or break ('AIR') a single block/slab at (x, y, z) with immediate chunk remeshing and dynamic water updates.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "x": {"type": "integer"},
                "y": {"type": "integer"},
                "z": {"type": "integer"},
                "block": {"type": "string", "description": "Block name (e.g. 'STONE', 'OAK LOG', 'AIR') or numeric ID"},
                "shape": {"type": "string", "enum": ["full", "bottom_slab", "top_slab"], "default": "full"},
            },
            "required": ["x", "y", "z", "block"],
        },
    },
    {
        "name": "fill_blocks",
        "description": "Fill or carve a 3D box [x1..x2, y1..y2, z1..z2] (up to 32,768 blocks) with optional hollow shell mode.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "x1": {"type": "integer"},
                "y1": {"type": "integer"},
                "z1": {"type": "integer"},
                "x2": {"type": "integer"},
                "y2": {"type": "integer"},
                "z2": {"type": "integer"},
                "block": {"type": "string"},
                "shape": {"type": "string", "enum": ["full", "bottom_slab", "top_slab"], "default": "full"},
                "hollow": {"type": "boolean", "default": False},
            },
            "required": ["x1", "y1", "z1", "x2", "y2", "z2", "block"],
        },
    },
    {
        "name": "get_environment_at",
        "description": "Query biome, surface height, water depth, air temperature, wind speed/shelter, and soil NPK/pH at (x, y, z).",
        "inputSchema": {
            "type": "object",
            "properties": {
                "x": {"type": "integer"},
                "y": {"type": "integer"},
                "z": {"type": "integer"},
            },
            "required": ["x", "y", "z"],
        },
    },
    {
        "name": "spawn_campfire",
        "description": "Spawn a 3D campfire (lit or unlit) at (x, y, z) with live thermodynamics heat emission.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "x": {"type": "integer"},
                "y": {"type": "integer"},
                "z": {"type": "integer"},
                "lit": {"type": "boolean", "default": True},
            },
            "required": ["x", "y", "z"],
        },
    },
    {
        "name": "save_schematic",
        "description": "Capture a live world box [x1..x2, y1..y2, z1..z2] (defaults to the 24x24x24 Schematic Editor pad) to schematics/<name>.vschem.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "name": {"type": "string"},
                "x1": {"type": "integer"},
                "y1": {"type": "integer"},
                "z1": {"type": "integer"},
                "x2": {"type": "integer"},
                "y2": {"type": "integer"},
                "z2": {"type": "integer"},
            },
            "required": ["name"],
        },
    },
    {
        "name": "paste_schematic",
        "description": "Paste a saved schematics/<name>.vschem into the live world at origin (x, y, z).",
        "inputSchema": {
            "type": "object",
            "properties": {
                "name": {"type": "string"},
                "x": {"type": "integer"},
                "y": {"type": "integer"},
                "z": {"type": "integer"},
            },
            "required": ["name", "x", "y", "z"],
        },
    },
    {
        "name": "show_toast",
        "description": "Display a monochrome HUD toast banner message in-game.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "message": {"type": "string"},
                "duration": {"type": "number", "default": 3.2},
            },
            "required": ["message"],
        },
    },
    {
        "name": "generate_structure",
        "description": (
            "Run the 4-pass procedural structure generator for 'castle', 'farmland' (with live 10-stage Rice crops), "
            "or 'village' (road spine, central square, well, campfire, and auto-oriented Tudor cottages) inside [x1..x2, y1, z1..z2]."
        ),
        "inputSchema": {
            "type": "object",
            "properties": {
                "kind": {"type": "string", "enum": ["castle", "farmland", "village"], "default": "castle"},
                "x1": {"type": "integer"},
                "y1": {"type": "integer"},
                "z1": {"type": "integer"},
                "x2": {"type": "integer"},
                "z2": {"type": "integer"},
                "seed_offset": {"type": "integer", "default": 0},
            },
            "required": ["kind", "x1", "y1", "z1", "x2", "z2"],
        },
    },
]

LOCAL_HANDLERS = {
    "list_blocks": tool_list_blocks,
    "list_schematics": tool_list_schematics,
    "create_schematic": tool_create_schematic,
}


def dispatch_tool(name: str, args: dict[str, Any]) -> dict[str, Any]:
    if name in LOCAL_HANDLERS:
        try:
            return LOCAL_HANDLERS[name](args)
        except Exception as exc:
            return {"ok": False, "error": str(exc)}
    return send_game_command(name, args)


def write_message(msg: dict[str, Any]) -> None:
    sys.stdout.write(json.dumps(msg, separators=(",", ":")) + "\n")
    sys.stdout.flush()


def handle_rpc(msg: dict[str, Any]) -> None:
    method = msg.get("method")
    msg_id = msg.get("id")
    params = msg.get("params") or {}

    if method == "initialize":
        write_message(
            {
                "jsonrpc": "2.0",
                "id": msg_id,
                "result": {
                    "protocolVersion": PROTOCOL_VERSION,
                    "capabilities": {"tools": {"listChanged": False}},
                    "serverInfo": SERVER_INFO,
                },
            }
        )
        return

    if method == "notifications/initialized":
        return

    if method == "ping":
        write_message({"jsonrpc": "2.0", "id": msg_id, "result": {}})
        return

    if method == "tools/list":
        write_message({"jsonrpc": "2.0", "id": msg_id, "result": {"tools": TOOLS}})
        return

    if method == "tools/call":
        tool_name = params.get("name", "")
        arguments = params.get("arguments") or {}
        outcome = dispatch_tool(tool_name, arguments)
        is_error = not bool(outcome.get("ok", False))
        text = json.dumps(outcome.get("result") if not is_error else {"error": outcome.get("error")}, indent=2)
        write_message(
            {
                "jsonrpc": "2.0",
                "id": msg_id,
                "result": {
                    "content": [{"type": "text", "text": text}],
                    "isError": is_error,
                },
            }
        )
        return

    if msg_id is not None:
        write_message(
            {
                "jsonrpc": "2.0",
                "id": msg_id,
                "error": {"code": -32601, "message": f"Method not found: {method}"},
            }
        )


def main() -> None:
    for raw_line in sys.stdin:
        line = raw_line.strip()
        if not line:
            continue
        try:
            msg = json.loads(line)
        except json.JSONDecodeError:
            continue
        if isinstance(msg, dict):
            handle_rpc(msg)


if __name__ == "__main__":
    main()
