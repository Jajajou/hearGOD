# What was said last in the chats of this repo. Read only.
# Run: /usr/bin/python3 last_chat.py             the chats, newest first
#      /usr/bin/python3 last_chat.py <id> [n]    the last n messages (20) of the chat whose id starts with <id>
#      /usr/bin/python3 last_chat.py --selftest
import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

# Blocks that the tool puts into a message; nobody said them.
NOISE = ("<ide_", "<system-reminder", "<local-command", "<command-", "<task-notification", "[Request interrupted")
LONGEST = 1500

def chat_folder():
    """Chats are kept under the path of the main checkout, also when this runs in a worktree."""
    git = subprocess.run(["git", "rev-parse", "--path-format=absolute", "--git-common-dir"], capture_output=True, text=True, check=True).stdout.strip()
    return Path.home() / ".claude/projects" / re.sub(r"[^A-Za-z0-9]", "-", str(Path(git).parent))

def said(line):
    """(time, who, text) of one line of a chat, or None when nobody said anything in it."""
    try:
        d = json.loads(line)
    except ValueError:
        return None  # the last line of a chat that is being written
    if d.get("type") not in ("user", "assistant") or d.get("isMeta") or d.get("isSidechain"):
        return None
    content = (d.get("message") or {}).get("content") or []
    blocks = [content] if isinstance(content, str) else [b.get("text", "") for b in content if isinstance(b, dict) and b.get("type") == "text"]
    text = "\n".join(b.strip() for b in blocks if b.strip() and not b.lstrip().startswith(NOISE))
    return (d.get("timestamp", "")[:16], "summary" if d.get("isCompactSummary") else d["type"], text) if text else None

def messages(path):
    with open(path, errors="ignore") as f:
        return [m for m in map(said, f) if m]

def list_chats(folder):
    here = os.environ.get("CLAUDE_CODE_SESSION_ID")
    for path in sorted(folder.glob("*.jsonl"), key=lambda p: -p.stat().st_mtime)[:8]:
        all_said = messages(path)
        asked = [m for m in all_said if m[1] == "user"]
        if asked:
            mark = " (this chat)" if path.stem == here else ""
            print(f"{path.stem[:8]}{mark} | last {all_said[-1][0]} UTC | {len(asked)} messages of the user | last one: {asked[-1][2][:120]!r}")

def show(folder, start, n):
    found = [p for p in folder.glob("*.jsonl") if p.stem.startswith(start)]
    if len(found) != 1:
        sys.exit(f"{len(found)} chats start with {start!r}. Run without arguments to see them.")
    for when, who, text in messages(found[0])[-n:]:
        print(f"## {when} UTC {who}\n{text[:LONGEST]}{' [...]' if len(text) > LONGEST else ''}\n")

def selftest():
    line = lambda **k: json.dumps({"timestamp": "2027-01-01T08:00:00Z", **k})
    block = lambda t: {"type": "text", "text": t}
    lines = [
        line(type="user", message={"content": [block("<ide_opened_file>x</ide_opened_file>"), block("làm tiếp")]}),
        line(type="user", message={"content": "<task-notification>done</task-notification>"}),
        line(type="assistant", isSidechain=True, message={"content": [block("a helper")]}),
        line(type="assistant", message={"content": [{"type": "tool_use", "name": "Bash"}]}),
        line(type="user", isCompactSummary=True, message={"content": "what was before"}),
        '{"type": "assist',
    ]
    with tempfile.NamedTemporaryFile("w", suffix=".jsonl") as f:
        f.write("\n".join(lines)); f.flush()
        assert messages(f.name) == [("2027-01-01T08:00", "user", "làm tiếp"), ("2027-01-01T08:00", "summary", "what was before")]
    print("selftest ok")

if __name__ == "__main__":
    args = sys.argv[1:]
    if args == ["--selftest"]:
        selftest()
    elif args:
        show(chat_folder(), args[0], int(args[1]) if len(args) > 1 else 20)
    else:
        list_chats(chat_folder())
