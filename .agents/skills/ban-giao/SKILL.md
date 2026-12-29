---
name: ban-giao
description: Hand work over from one chat to the next. Use when the founder says "bàn giao", "sang chat mới" or "dừng ở đây" (write the page), and when a new chat starts with "làm tiếp", "tiếp tục", "đang làm tới đâu" (read it, say the plan, wait for the yes).
---

# Bàn giao

Pages: `~/Notes/heargod/dang-lam/<ticket or short name>.md`, one page per piece of work. Local only, never in git: this repo is public.

## "Bàn giao": write the page

1. Stop at a safe place. Commit unfinished work as `wip:` on its own branch, never on `develop`. No push, no PR just for this.
2. Write or update the page, 40 lines at most, in Vietnamese:

```markdown
---
trang-thai: dang-lam
ngay: 2027-01-05
chat: <Claude: first 8 characters of $CLAUDE_CODE_SESSION_ID. Other agents: the name of the agent>
nhanh: feat/HG-<n>
---
## Mục tiêu
What the founder wants and why, in their own words where it matters.
## Đã xong
Each point with its proof: PR, commit, test, picture.
## Đang dở
What is half done, what fails, with the exact error.
## Bước tiếp theo
The first action, exact enough to start at once.
## Chờ founder
Open questions. Write "không có" when there are none.
## Đừng làm lại
What was tried and did not work, and why.
```

3. A lesson that holds longer than this work goes into a test, `AGENTS.md` or memory, not on this page.
4. Tell the founder what is still open and that `/clear` is safe now. When helpers or CI watchers of this chat still run, say so: `/clear` is not safe yet.

## "Làm tiếp": pick up

1. Read the pages with `trang-thai: dang-lam`.
2. `/usr/bin/python3 .agents/skills/ban-giao/last_chat.py` lists the chats; run it again with the id of the newest other chat. Do this also when there is a page: the chat may have gone on after it. It shows chats of Claude Code only. After work in another agent, such as Freebuff, the page, git and `docs/PLAN.md` are the only sources.
3. Look at the real state: `git worktree list`, `git log origin/develop -5`, `gh pr list`. Where the page and git differ, git is right.
4. A chat with a message in the last 10 minutes may still work. Do not touch its branch or worktree; ask the founder which chat goes on.
5. Report and stop. This message ends the turn: until the founder answers only read, no edits, no branch, no helpers. In Vietnamese, short:
   - **Mục tiêu** and **Đang ở đâu**, one line each.
   - **Tôi định làm:** the one next step, what changes for the user, and what stays out.
   - **Chờ bạn:** open questions that block this step; name the others in one line.
   - Last line, a question of its own: "Tôi làm việc này nhé?" With more than one open piece of work: offer them and recommend one.
6. After the yes go on without more questions about the same step. Do not redo finished work.
7. When the work is merged, set `trang-thai: xong`.
